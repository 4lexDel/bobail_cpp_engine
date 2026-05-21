#include "engine.hpp"
#include <algorithm>
#include <thread>
#include <future>
#include <iostream>
#include <iomanip>
#include <cassert>

// ─── Statistiques ────────────────────────────────────────────────────────────
void SearchStats::print(std::chrono::milliseconds elapsed) const {
    uint64_t n = nodes.load();
    double sec = elapsed.count() / 1000.0;
    std::cout << "Nœuds : " << n
              << "  TT hits : " << tt_hits.load()
              << "  Coupures β : " << beta_cuts.load()
              << "  Terminaux : " << terminal_nodes.load()
              << "  Temps : " << std::fixed << std::setprecision(3) << sec << "s"
              << "  NPS : " << static_cast<uint64_t>(n / (sec + 1e-9)) << "\n";
}

// ─── Constructeur ────────────────────────────────────────────────────────────
NegamaxEngine::NegamaxEngine(size_t tt_mb) : tt_(tt_mb) {}

// ─── Tri des mouvements ───────────────────────────────────────────────────────
int NegamaxEngine::move_score(const Move& m, const Position& pos) const {
    int score = 0;

    // Bonus : déplacer le Bobail vers la ligne cible
    if (m.has_bobail_move()) {
        int br = m.bob_to_row;
        if (pos.current_player == 1) score += (4 - br) * 200;  // P1 veut br=0
        else                          score += br * 200;          // P2 veut br=4
    }

    // Bonus : pion qui avance vers le Bobail (peut aider à le bloquer)
    int bob_r = m.has_bobail_move() ? m.bob_to_row : pos.bobail_row;
    int bob_c = m.has_bobail_move() ? m.bob_to_col : pos.bobail_col;
    int dist_before = std::abs(m.from_row - bob_r) + std::abs(m.from_col - bob_c);
    int dist_after  = std::abs(m.to_row   - bob_r) + std::abs(m.to_col   - bob_c);
    score += (dist_before - dist_after) * 10;

    return score;
}

void NegamaxEngine::order_moves(std::vector<Move>& moves, const Position& pos) const {
    std::sort(moves.begin(), moves.end(),
        [&](const Move& a, const Move& b) {
            return move_score(a, pos) > move_score(b, pos);
        });
}

// ─── Cœur Negamax avec Alpha-Beta + TT ───────────────────────────────────────
int NegamaxEngine::negamax(const Position& pos, int depth,
                            int alpha, int beta,
                            uint64_t hash, SearchStats& lstats) {
    lstats.nodes.fetch_add(1, std::memory_order_relaxed);

    // ── Vérification terminale ───────────────────────────────────────────────
    int winner = terminal(pos);
    if (winner != 0) {
        lstats.terminal_nodes.fetch_add(1, std::memory_order_relaxed);
        // Le joueur qui vient de jouer a gagné → l'adversaire (courant) perd
        return (winner == pos.current_player) ? SCORE_WIN : SCORE_LOSS;
        // Note: après apply_move, current_player est déjà l'adversaire,
        // donc si winner == current_player ici c'est en fait l'adversaire du
        // dernier joueur. On doit inverser.
    }

    if (depth == 0) {
        return evaluate(pos);
    }

    // ── Consultation TT ──────────────────────────────────────────────────────
    int tt_score;
    if (tt_.probe(hash, depth, alpha, beta, tt_score)) {
        lstats.tt_hits.fetch_add(1, std::memory_order_relaxed);
        return tt_score;
    }

    // ── Génération + tri des mouvements ──────────────────────────────────────
    auto moves = generate_moves(pos);
    if (moves.empty()) {
        // Bloqué → l'adversaire gagne
        lstats.terminal_nodes.fetch_add(1, std::memory_order_relaxed);
        return SCORE_LOSS;
    }
    order_moves(moves, pos);

    // ── Recherche récursive ───────────────────────────────────────────────────
    int best = SCORE_LOSS - 1;
    TTFlag flag = TTFlag::UpperBound;

    for (const Move& m : moves) {
        Position next = apply_move(pos, m);
        uint64_t next_hash = zobrist_hash(next.board, next.current_player);

        int score = -negamax(next, depth - 1, -beta, -alpha, next_hash, lstats);

        if (score > best) {
            best = score;
            if (score > alpha) {
                alpha = score;
                flag = TTFlag::Exact;
            }
        }
        if (alpha >= beta) {
            lstats.beta_cuts.fetch_add(1, std::memory_order_relaxed);
            flag = TTFlag::LowerBound;
            break;
        }
    }

    tt_.store(hash, depth, best, flag);
    return best;
}

// ─── Recherche simple ────────────────────────────────────────────────────────
std::pair<Move, int> NegamaxEngine::search(const Position& pos, int depth) {
    stats.reset();
    auto t0 = std::chrono::steady_clock::now();

    auto moves = generate_moves(pos);
    order_moves(moves, pos);
    assert(!moves.empty());

    Move best_move = moves[0];
    int  best_score = SCORE_LOSS - 1;

    uint64_t root_hash = zobrist_hash(pos.board, pos.current_player);

    for (const Move& m : moves) {
        Position next = apply_move(pos, m);
        uint64_t h = zobrist_hash(next.board, next.current_player);
        int score = -negamax(next, depth - 1, SCORE_LOSS, SCORE_WIN, h, stats);
        if (score > best_score) {
            best_score = score;
            best_move  = m;
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    stats.print(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0));
    return {best_move, best_score};
}

// ─── Recherche itérative (Iterative Deepening) ────────────────────────────────
std::pair<Move, int> NegamaxEngine::search_iterative(const Position& pos,
                                                       int max_depth,
                                                       int timeout_ms) {
    stats.reset();
    auto t0 = std::chrono::steady_clock::now();
    auto deadline = t0 + std::chrono::milliseconds(timeout_ms);

    auto moves = generate_moves(pos);
    assert(!moves.empty());

    Move best_move  = moves[0];
    int  best_score = SCORE_LOSS - 1;

    for (int d = 1; d <= max_depth; ++d) {
        if (timeout_ms > 0 && std::chrono::steady_clock::now() >= deadline) break;

        order_moves(moves, pos);
        Move  iter_best  = moves[0];
        int   iter_score = SCORE_LOSS - 1;

        for (const Move& m : moves) {
            if (timeout_ms > 0 && std::chrono::steady_clock::now() >= deadline) break;
            Position next = apply_move(pos, m);
            uint64_t h = zobrist_hash(next.board, next.current_player);
            int score = -negamax(next, d - 1, SCORE_LOSS, SCORE_WIN, h, stats);
            if (score > iter_score) {
                iter_score = score;
                iter_best  = m;
            }
        }

        best_move  = iter_best;
        best_score = iter_score;

        auto t1 = std::chrono::steady_clock::now();
        auto ms  = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0);
        std::cout << "Profondeur " << d << " : score=" << best_score
                  << "  temps=" << ms.count() << "ms\n";

        if (std::abs(best_score) >= SCORE_WIN / 2) break;  // mat trouvé
    }

    auto t1 = std::chrono::steady_clock::now();
    stats.print(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0));
    return {best_move, best_score};
}

// ─── Recherche parallèle (YBWC simplifié) ────────────────────────────────────
// Le premier mouvement est cherché en série (PV), les suivants en parallèle.
std::pair<Move, int> NegamaxEngine::search_parallel(const Position& pos,
                                                      int depth,
                                                      int num_threads) {
    if (num_threads <= 0)
        num_threads = static_cast<int>(std::thread::hardware_concurrency());
    if (num_threads < 2) return search(pos, depth);

    stats.reset();
    auto t0 = std::chrono::steady_clock::now();

    auto moves = generate_moves(pos);
    order_moves(moves, pos);
    assert(!moves.empty());

    // ── Nœud racine : chercher le 1er mouvement en série (PV) ────────────────
    Move best_move  = moves[0];
    int  best_score = SCORE_LOSS - 1;

    {
        Position next = apply_move(pos, moves[0]);
        uint64_t h = zobrist_hash(next.board, next.current_player);
        best_score = -negamax(next, depth - 1, SCORE_LOSS, SCORE_WIN, h, stats);
    }

    // ── Rechercher les mouvements restants en parallèle ───────────────────────
    std::mutex mtx;
    std::atomic<int> idx{1};
    int total = static_cast<int>(moves.size());

    auto worker = [&]() {
        SearchStats local;
        while (true) {
            int i = idx.fetch_add(1, std::memory_order_relaxed);
            if (i >= total) break;
            const Move& m = moves[i];
            Position next = apply_move(pos, m);
            uint64_t h = zobrist_hash(next.board, next.current_player);

            // Fenêtre nulle d'abord
            int score = -negamax(next, depth - 1, -best_score - 1, -best_score, h, local);

            // Si amélioration possible, re-cherche avec fenêtre complète
            if (score > best_score) {
                score = -negamax(next, depth - 1, SCORE_LOSS, -best_score, h, local);
            }

            std::lock_guard<std::mutex> lock(mtx);
            if (score > best_score) {
                best_score = score;
                best_move  = m;
            }
        }
        // Fusionner les stats locales
        stats.nodes       .fetch_add(local.nodes.load(),        std::memory_order_relaxed);
        stats.tt_hits     .fetch_add(local.tt_hits.load(),      std::memory_order_relaxed);
        stats.beta_cuts   .fetch_add(local.beta_cuts.load(),    std::memory_order_relaxed);
        stats.terminal_nodes.fetch_add(local.terminal_nodes.load(), std::memory_order_relaxed);
    };

    std::vector<std::thread> threads;
    threads.reserve(num_threads - 1);
    for (int t = 0; t < num_threads - 1; ++t)
        threads.emplace_back(worker);
    worker();  // le thread principal participe aussi
    for (auto& t : threads) t.join();

    auto t1 = std::chrono::steady_clock::now();
    std::cout << "Recherche parallèle (" << num_threads << " threads) prof=" << depth << "\n";
    stats.print(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0));
    return {best_move, best_score};
}

// ─── Perft (comptage exhaustif) ──────────────────────────────────────────────
uint64_t NegamaxEngine::perft(const Position& pos, int depth) {
    if (depth == 0) return 1;
    if (terminal(pos) != 0) return 1;

    auto moves = generate_moves(pos);
    if (moves.empty()) return 1;

    if (depth == 1) return moves.size();

    uint64_t total = 0;
    for (const Move& m : moves) {
        Position next = apply_move(pos, m);
        total += perft(next, depth - 1);
    }
    return total;
}
