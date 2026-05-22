#include "engine.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <thread>
#include <unordered_map>

// ─── Stats ────────────────────────────────────────────────────────────────────
void MCTSStats::print(double sec, int threads) const {
    uint64_t s = simulations.load();
    std::cout << "Simulations : " << s
              << "  Threads : " << threads
              << "  Temps : " << std::fixed << std::setprecision(3) << sec << "s"
              << "  Sim/s : " << (uint64_t)(s / (sec + 1e-9)) << "\n";
    if (s > 0)
        std::cout << "  Prof. rollout moy : "
                  << std::setprecision(1)
                  << (double)rollout_depth_sum.load() / s
                  << "  Rollouts terminaux : " << terminal_rollouts.load() << "\n";
}

// ─── Constructeur ────────────────────────────────────────────────────────────
MCTSEngine::MCTSEngine(size_t n) : pool_per_thread_(n) {}

// ═══════════════════════════════════════════════════════════════════════════════
//  Politique de rollout biaisée
//
//  Chaque coup reçoit un poids entier proportionnel à la proximité du Bobail
//  vers la ligne cible du joueur courant APRÈS ce coup.
//    P1 (veut br=0) : score = 4 - bob_row_après  (max quand br=0)
//    P2 (veut br=4) : score = bob_row_après       (max quand br=4)
//  Tirage pondéré (pas de flottant dans la boucle critique).
// ═══════════════════════════════════════════════════════════════════════════════
Move MCTSEngine::rollout_pick(const std::vector<Move>& moves,
                               const Position& pos,
                               std::mt19937& rng) const {
    static constexpr int BIAS  = 6;   // poids minimum pour tous les coups
    static constexpr int MAX_M = 512; // taille tableau pile (moves.size() <= ~320)

    int weights[MAX_M];
    int total = 0;
    int best_score = -1;

    // Passe 1 : calculer les scores et trouver le max
    for (size_t i = 0; i < moves.size(); ++i) {
        int bob_r = moves[i].has_bobail_move() ? moves[i].bob_to_row : pos.bobail_row;
        int score = (pos.current_player == 1) ? (N - 1 - bob_r) : bob_r;
        weights[i] = score;
        if (score > best_score) best_score = score;
    }

    // Passe 2 : normaliser + ajouter BIAS (garantit poids > 0 pour tous)
    for (size_t i = 0; i < moves.size(); ++i) {
        weights[i] = BIAS + (weights[i] - best_score); // ∈ [BIAS-range .. BIAS]
        total += weights[i];
    }

    // Tirage pondéré
    std::uniform_int_distribution<int> d(0, total - 1);
    int pick = d(rng);
    for (size_t i = 0; i < moves.size(); ++i) {
        pick -= weights[i];
        if (pick < 0) return moves[i];
    }
    return moves.back();
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Boucle de simulation (un seul thread, un seul arbre)
//
//  Chaque itération :
//    1. SÉLECTION  – descente UCT depuis la racine
//    2. EXPANSION  – ajouter un enfant (progressive widening)
//    3. ROLLOUT    – simulation aléatoire biaisée jusqu'au terminal
//    4. BACKPROP   – remettre les stats à jour en remontant
// ═══════════════════════════════════════════════════════════════════════════════
void MCTSEngine::simulate(MCTSNode* root, const Position& root_pos,
                           const std::atomic<bool>& stop, ThreadCtx& ctx) {
    auto& rng  = ctx.rng;
    auto& pool = ctx.pool;

    while (!stop.load(std::memory_order_relaxed)) {
        if (pool.remaining() == 0) break;  // pool épuisé

        // ── 1. SÉLECTION ─────────────────────────────────────────────────────
        // Descendre en choisissant à chaque nœud l'enfant avec le meilleur UCT.
        // S'arrêter dès qu'on trouve :
        //   - un nœud terminal
        //   - un nœud avec des coups non-expandés (→ expansion)
        //   - un nœud sans enfants (feuille non terminale, pas assez visité)
        Position  pos  = root_pos;
        MCTSNode* node = root;

        while (node->untried.empty() && !node->children.empty()) {
            if (terminal(pos) != 0) break;

            // UCT : choisir l'enfant maximisant w/v + C*sqrt(log(N)/v)
            int       parent_v = node->visits;
            MCTSNode* best     = nullptr;
            double    best_val = -1e18;

            for (MCTSNode* ch : node->children) {
                double val = ch->uct_value(parent_v);
                if (val > best_val) { best_val = val; best = ch; }
            }

            if (!best) break;
            pos  = apply_move(pos, best->move);
            node = best;
        }

        // ── 2. EXPANSION ─────────────────────────────────────────────────────
        // Si le nœud est terminal → pas d'expansion, rollout direct.
        // Sinon, on expand UN enfant aléatoire parmi les non-essayés,
        // mais seulement si le nœud a été visité suffisamment de fois.
        if (terminal(pos) == 0 && !node->untried.empty()
            && node->visits >= EXPAND_THRESH) {

            // Choisir un coup aléatoire parmi les non-expandés
            std::uniform_int_distribution<int> d(0, (int)node->untried.size() - 1);
            int idx = d(rng);
            Move m  = node->untried[idx];
            // Supprimer le coup choisi (swap + pop pour O(1))
            node->untried[idx] = node->untried.back();
            node->untried.pop_back();

            Position child_pos  = apply_move(pos, m);
            MCTSNode* child     = pool.alloc();
            if (!child) goto backprop;

            child->init(node, m, pos.current_player,
                        generate_moves(child_pos));
            node->children.push_back(child);

            pos  = child_pos;
            node = child;
        }

        backprop: {
        // ── 3. ROLLOUT ────────────────────────────────────────────────────────
        // Simulation biaisée depuis `pos` jusqu'au terminal (ou MAX_ROLLOUT).
        Position sim   = pos;
        int      depth = 0;
        int      winner = 0;

        while (depth < MAX_ROLLOUT) {
            winner = terminal(sim);
            if (winner != 0) {
                stats.terminal_rollouts.fetch_add(1, std::memory_order_relaxed);
                break;
            }
            auto moves = generate_moves(sim);
            if (moves.empty()) {
                // Bloqué sans coup = adversaire du courant gagne
                winner = (sim.current_player == 1) ? 2 : 1;
                stats.terminal_rollouts.fetch_add(1, std::memory_order_relaxed);
                break;
            }
            sim = apply_move(sim, rollout_pick(moves, sim, rng));
            ++depth;
        }
        stats.rollout_depth_sum.fetch_add(depth, std::memory_order_relaxed);

        // ── 4. BACKPROPAGATION ────────────────────────────────────────────────
        // Remonter depuis `node` jusqu'à la racine.
        // À chaque nœud : visits++, et wins++ si le joueur qui a joué pour créer
        // ce nœud (player_who_moved) est le gagnant.
        MCTSNode* cur = node;
        while (cur != nullptr) {
            cur->visits++;
            if (winner != 0 && cur->player_who_moved == winner)
                cur->wins++;
            cur = cur->parent;
        }

        stats.simulations.fetch_add(1, std::memory_order_relaxed);
        } // backprop
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Recherche principale : Root Parallelism
//
//  Chaque thread tourne avec son propre arbre indépendant (ThreadCtx).
//  À la fin, on agrège les visites des enfants racines pour voter le meilleur coup.
// ═══════════════════════════════════════════════════════════════════════════════
std::pair<Move, int64_t> MCTSEngine::search(const Position& pos,
                                              int ms, int threads) {
    if (threads <= 0)
        threads = std::max(1, (int)std::thread::hardware_concurrency());

    stats.reset();
    auto t0 = std::chrono::steady_clock::now();

    auto root_moves = generate_moves(pos);
    if (root_moves.empty()) {
        std::cerr << "[MCTS] Aucun coup possible !\n";
        return {};
    }

    // ── Créer un contexte par thread ─────────────────────────────────────────
    std::vector<std::unique_ptr<ThreadCtx>> ctxs;
    ctxs.reserve(threads);

    std::random_device rd;
    for (int t = 0; t < threads; ++t) {
        uint64_t seed = (uint64_t)rd()
                      ^ ((uint64_t)rd() << 32)
                      ^ ((uint64_t)t * 6364136223846793005ULL);
        ctxs.push_back(std::make_unique<ThreadCtx>(pool_per_thread_, seed));

        // Nœud racine dans ce pool
        MCTSNode* root = ctxs[t]->pool.alloc();
        // Chaque arbre mélange les coups différemment pour diversifier
        auto shuffled = root_moves;
        std::shuffle(shuffled.begin(), shuffled.end(), ctxs[t]->rng);
        root->init(nullptr, Move{}, 0 /* racine sans joueur */, std::move(shuffled));
    }

    // ── Lancer threads + timer ────────────────────────────────────────────────
    std::atomic<bool> stop{false};
    std::thread timer([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        stop.store(true, std::memory_order_relaxed);
    });

    auto get_root = [&](int t) -> MCTSNode* {
        return &ctxs[t]->pool.data[0];
    };

    std::vector<std::thread> workers;
    workers.reserve(threads);
    for (int t = 0; t < threads; ++t)
        workers.emplace_back([&, t] {
            simulate(get_root(t), pos, stop, *ctxs[t]);
        });
    for (auto& w : workers) w.join();
    timer.join();

    // ── Agrégation des visites (vote par move_id) ─────────────────────────────
    // Chaque arbre peut avoir exploré des enfants différents. On somme les
    // visites pour chaque move_id à travers tous les arbres.
    std::unordered_map<int, int64_t> agg_vis, agg_win;
    std::unordered_map<int, Move>    id2move;

    for (int t = 0; t < threads; ++t) {
        MCTSNode* root = get_root(t);
        for (MCTSNode* ch : root->children) {
            int mid        = move_id(ch->move);
            agg_vis[mid]  += ch->visits;
            agg_win[mid]  += ch->wins;
            id2move[mid]   = ch->move;
        }
    }

    // Coup le plus visité (critère robuste, indépendant du score)
    Move    best_move   = root_moves[0];
    int64_t best_visits = -1;
    for (auto& [mid, vis] : agg_vis) {
        if (vis > best_visits) {
            best_visits = vis;
            best_move   = id2move[mid];
        }
    }

    // ── Affichage top 5 ───────────────────────────────────────────────────────
    double sec = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - t0).count() / 1000.0;

    auto rc = [](int r, int c) {
        return std::string(1, 'A' + c) + std::to_string(r + 1);
    };
    auto mstr = [&](const Move& m) -> std::string {
        std::string s;
        if (m.has_bobail_move())
            s += "B→" + rc(m.bob_to_row, m.bob_to_col) + " ";
        s += rc(m.from_row, m.from_col) + "→" + rc(m.to_row, m.to_col);
        return s;
    };

    struct MI { int mid; int64_t vis, win; };
    std::vector<MI> top;
    top.reserve(agg_vis.size());
    for (auto& [mid, vis] : agg_vis)
        top.push_back({mid, vis, agg_win[mid]});
    std::sort(top.begin(), top.end(),
              [](const MI& a, const MI& b){ return a.vis > b.vis; });

    std::cout << "\n── Top coups (agrégé " << threads << " arbres) ──\n";
    int shown = std::min(5, (int)top.size());
    for (int i = 0; i < shown; ++i) {
        double wr = top[i].vis > 0 ? 100.0 * top[i].win / top[i].vis : 0.0;
        std::cout << "  [" << i+1 << "] "
                  << std::left  << std::setw(22) << mstr(id2move[top[i].mid])
                  << " vis="    << std::setw(8)  << top[i].vis
                  << " wr="     << std::fixed << std::setprecision(1) << wr << "%\n";
    }
    std::cout << "\n";
    stats.print(sec, threads);

    return {best_move, best_visits};
}

// ─── Perft ────────────────────────────────────────────────────────────────────
uint64_t MCTSEngine::perft(const Position& pos, int depth) {
    if (depth == 0)             return 1;
    if (terminal(pos) != 0)     return 1;
    auto moves = generate_moves(pos);
    if (moves.empty())          return 1;
    if (depth == 1)             return moves.size();
    uint64_t total = 0;
    for (const Move& m : moves)
        total += perft(apply_move(pos, m), depth - 1);
    return total;
}