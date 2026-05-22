#pragma once
#include "bobail.hpp"
#include <atomic>
#include <chrono>
#include <memory>
#include <vector>
#include <random>
#include <string>

// ═══════════════════════════════════════════════════════════════════════════════
//  MCTS – Monte Carlo Tree Search pour Bobail
//
//  Architecture : ROOT PARALLELISM
//   → Chaque thread possède son propre arbre indépendant.
//   → Zéro contention : pas d'atomique ni de mutex dans les nœuds.
//   → À la fin, les visites sont agrégées par move_id pour voter le meilleur coup.
//
//  Optimisations :
//   1. UCT  (Upper Confidence Bound for Trees)
//   2. Memory Pool linéaire – allocation O(1), reset entre coups
//   3. Progressive Widening – expansion un enfant à la fois
//   4. Rollout biaisé – politique softmax heuristique légère vers la ligne cible
//   5. Root Parallelism – N arbres indépendants, vote final par visites
// ═══════════════════════════════════════════════════════════════════════════════

static constexpr double UCT_C        = 1.41421356; // √2
static constexpr int    EXPAND_THRESH = 2;          // visites avant d'ouvrir un nœud
static constexpr int    MAX_ROLLOUT   = 200;         // profondeur max simulation

// ─── Encodage compact d'un coup (pour l'agrégation inter-arbres) ─────────────
// bob ∈ [0,25]  (0 = pas de mvt Bobail, 1..25 = case cible bob_r*5+bob_c + 1)
// from, to ∈ [0,24]
// → id < 26 * 25 * 25 = 16 250
static constexpr int MOVE_ID_RANGE = 26 * 25 * 25;

inline int move_id(const Move& m) {
    int bob  = m.has_bobail_move() ? (m.bob_to_row * N + m.bob_to_col + 1) : 0;
    int from = m.from_row * N + m.from_col;
    int to   = m.to_row   * N + m.to_col;
    return bob * 625 + from * 25 + to;
}

// ─── Nœud MCTS ───────────────────────────────────────────────────────────────
// Accédé par UN SEUL thread → pas d'atomique, pas de mutex.
// Taille ≈ 64 octets.  200 000 nœuds ≈ 12 Mo par thread.
struct MCTSNode {
    int32_t visits{0};
    // `wins` = nombre de victoires du joueur `player_who_moved`
    // (le joueur qui a joué le coup `move` pour créer ce nœud)
    int32_t wins{0};

    MCTSNode* parent{nullptr};
    Move      move{};
    int       player_who_moved{0};   // 1 ou 2  (0 pour la racine)

    std::vector<MCTSNode*> children;
    std::vector<Move>      untried;  // coups non encore expandés

    MCTSNode() = default;
    // Non copiable (vecteurs, pointeur parent)
    MCTSNode(const MCTSNode&)            = delete;
    MCTSNode& operator=(const MCTSNode&) = delete;

    void init(MCTSNode* p, const Move& m, int player, std::vector<Move> moves) {
        visits           = 0;
        wins             = 0;
        parent           = p;
        move             = m;
        player_who_moved = player;
        untried          = std::move(moves);
        children.clear();
    }

    // Valeur UCT du point de vue du joueur courant (le parent sélectionne).
    //
    // Convention : `wins` compte les victoires de `player_who_moved`.
    // Le parent (current_player == player_who_moved) veut maximiser ses victoires
    // → maximiser w/v est toujours correct en jeu à 2 joueurs alternés.
    double uct_value(int parent_visits) const {
        if (visits == 0) return 1e9;
        double exploit = static_cast<double>(wins) / visits;
        double explore  = UCT_C * std::sqrt(std::log(parent_visits) / visits);
        return exploit + explore;
    }
};

// ─── Memory Pool linéaire (par thread) ───────────────────────────────────────
// Alloue des MCTSNode depuis un bloc contigu ; reset O(1) entre les coups.
struct NodePool {
    std::unique_ptr<MCTSNode[]> data;
    size_t capacity;
    size_t used{0};

    explicit NodePool(size_t cap) : data(std::make_unique<MCTSNode[]>(cap)), capacity(cap) {}
    MCTSNode* alloc() {
        if (used >= capacity) return nullptr;
        return &data[used++];
    }
    void reset() { used = 0; }
    size_t remaining() const { return capacity - used; }
};

// ─── Contexte par thread ──────────────────────────────────────────────────────
struct ThreadCtx {
    NodePool     pool;
    std::mt19937 rng;

    ThreadCtx(size_t pool_cap, uint64_t seed) : pool(pool_cap), rng(seed) {}
};

// ─── Statistiques ────────────────────────────────────────────────────────────
struct MCTSStats {
    std::atomic<uint64_t> simulations      {0};
    std::atomic<uint64_t> rollout_depth_sum{0};
    std::atomic<uint64_t> terminal_rollouts{0};

    void reset() { simulations = 0; rollout_depth_sum = 0; terminal_rollouts = 0; }
    void print(double sec, int threads) const;
};

// ─── Moteur ───────────────────────────────────────────────────────────────────
class MCTSEngine {
public:
    explicit MCTSEngine(size_t pool_nodes_per_thread = 300'000);

    // Recherche MCTS : `ms` millisecondes, `threads` = 0 → auto-détection CPU
    std::pair<Move, int64_t> search(const Position& pos,
                                     int ms      = 3000,
                                     int threads = 0);

    // Perft (validation de la génération de coups)
    uint64_t perft(const Position& pos, int depth);

    MCTSStats stats;

private:
    size_t pool_per_thread_;

    // Politique de rollout biaisée (softmax entier)
    Move rollout_pick(const std::vector<Move>& moves,
                      const Position& pos,
                      std::mt19937& rng) const;

    // Boucle de simulation pour un thread (un arbre)
    void simulate(MCTSNode* root, const Position& root_pos,
                  const std::atomic<bool>& stop, ThreadCtx& ctx);
};