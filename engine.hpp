#pragma once
#include "bobail.hpp"
#include "tt.hpp"
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>

// ─── Statistiques de recherche ────────────────────────────────────────────────
struct SearchStats {
    std::atomic<uint64_t> nodes{0};
    std::atomic<uint64_t> tt_hits{0};
    std::atomic<uint64_t> beta_cuts{0};
    std::atomic<uint64_t> terminal_nodes{0};

    void reset() {
        nodes.store(0); tt_hits.store(0);
        beta_cuts.store(0); terminal_nodes.store(0);
    }
    void print(std::chrono::milliseconds elapsed) const;
};

// ─── Moteur Negamax ───────────────────────────────────────────────────────────
class NegamaxEngine {
public:
    explicit NegamaxEngine(size_t tt_mb = 128);

    // Lance une recherche en profondeur fixe (mono-thread)
    std::pair<Move, int> search(const Position& pos, int depth);

    // Lance une recherche iterative deepening (avec timeout ms, 0 = pas de limite)
    std::pair<Move, int> search_iterative(const Position& pos, int max_depth,
                                          int timeout_ms = 0);

    // Lance une recherche parallèle (Young Brothers Wait Concept simplifié)
    std::pair<Move, int> search_parallel(const Position& pos, int depth,
                                         int num_threads = 0);

    // Exploration exhaustive depuis la position initiale
    // (compte les nœuds à chaque profondeur, style perft)
    uint64_t perft(const Position& pos, int depth);

    void clear_tt() { tt_.clear(); }

    SearchStats stats;

private:
    TranspositionTable tt_;

    int negamax(const Position& pos, int depth, int alpha, int beta,
                uint64_t hash, SearchStats& local_stats);

    // Tri des mouvements (move ordering)
    void order_moves(std::vector<Move>& moves, const Position& pos) const;

    // Score rapide d'un mouvement pour le tri
    int move_score(const Move& m, const Position& pos) const;
};
