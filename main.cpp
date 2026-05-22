#include "bobail.hpp"
#include "engine.hpp"
#include <iostream>
#include <string>
#include <thread>
#include <chrono>

// ─── Helpers affichage ────────────────────────────────────────────────────────
static std::string rc_str(int r, int c) {
    return std::string(1, 'A' + c) + std::to_string(r + 1);
}

static std::string move_str(const Move& m) {
    std::string s;
    if (m.has_bobail_move())
        s += "Bobail -> " + rc_str(m.bob_to_row, m.bob_to_col) + "  ";
    s += "Pion " + rc_str(m.from_row, m.from_col) + " -> " + rc_str(m.to_row, m.to_col);
    return s;
}

// ─── Perft ────────────────────────────────────────────────────────────────────
static void run_perft(MCTSEngine& engine) {
    Position pos = Position::initial();
    std::cout << "\n══════════════════════════════════════════\n";
    std::cout << "  PERFT – exploration exhaustive\n";
    std::cout << "══════════════════════════════════════════\n";
    std::cout << pos.to_string() << "\n";
    for (int d = 1; d <= 6; ++d) {
        auto t0 = std::chrono::steady_clock::now();
        uint64_t count = engine.perft(pos, d);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0).count();
        std::cout << "  Perft(" << d << ") = " << count
                  << "  [" << ms << " ms]\n";
        if (ms > 8000) { std::cout << "  (arrêt)\n"; break; }
    }
}

// ─── Demo recherche ───────────────────────────────────────────────────────────
static void run_search_demo(MCTSEngine& engine, int ms_budget, int threads) {
    Position pos = Position::initial();
    std::cout << "\n══════════════════════════════════════════\n";
    std::cout << "  MCTS – meilleur coup (position initiale)\n";
    std::cout << "  Budget : " << ms_budget << " ms  |  Threads : " << threads << "\n";
    std::cout << "══════════════════════════════════════════\n";
    std::cout << pos.to_string() << "\n";

    auto [move, visits] = engine.search(pos, ms_budget, threads);
    std::cout << ">>> Meilleur coup : " << move_str(move)
              << "  (" << visits << " visites)\n";

    // Tour suivant
    Position pos2 = apply_move(pos, move);
    std::cout << "\n" << pos2.to_string() << "\n";
    std::cout << "Réponse adversaire (MCTS " << ms_budget << " ms)...\n";
    auto [move2, visits2] = engine.search(pos2, ms_budget, threads);
    std::cout << ">>> Réponse : " << move_str(move2)
              << "  (" << visits2 << " visites)\n";
}

// ─── Joueur vs IA ─────────────────────────────────────────────────────────────
static void run_human_vs_ai(MCTSEngine& engine, int ai_player, int ms_budget, int threads) {
    Position pos = Position::initial();
    std::cout << "\n══════════════════════════════════════════\n";
    std::cout << "  JOUEUR vs IA  (IA = J" << ai_player
              << ", budget=" << ms_budget << "ms)\n";
    std::cout << "══════════════════════════════════════════\n";

    while (true) {
        std::cout << "\n" << pos.to_string();
        int w = terminal(pos);
        if (w != 0) { std::cout << "★ Joueur " << w << " gagne !\n"; break; }
        auto moves = generate_moves(pos);
        if (moves.empty()) { std::cout << "Aucun coup – match nul\n"; break; }

        Move chosen;
        if (pos.current_player == ai_player) {
            std::cout << "IA réfléchit...\n";
            auto [m, v] = engine.search(pos, ms_budget, threads);
            chosen = m;
            std::cout << "IA joue : " << move_str(m) << "\n";
        } else {
            for (int i = 0; i < (int)moves.size(); ++i)
                std::cout << "  [" << i << "] " << move_str(moves[i]) << "\n";
            std::cout << "Votre choix : ";
            int idx = 0; std::cin >> idx;
            if (idx < 0 || idx >= (int)moves.size()) idx = 0;
            chosen = moves[idx];
        }
        pos = apply_move(pos, chosen);
    }
}

// ─── Main ─────────────────────────────────────────────────────────────────────
int main(int argc, char* argv[]) {
    std::ios::sync_with_stdio(false);
    std::cout << std::unitbuf;  // flush après chaque opération
    std::cout << "╔══════════════════════════════════════════╗\n";
    std::cout << "║    Bobail MCTS Engine  (UCT+RAVE+MT)     ║\n";
    std::cout << "╚══════════════════════════════════════════╝\n";
    int hw = (int)std::thread::hardware_concurrency();
    std::cout << "CPU threads : " << hw << "\n\n";

    // pool_nodes par thread : 300 000 nœuds × ~6 KB/nœud (RAVE) ≈ 1.8 GB max
    // On réduit pour les machines normales ; ajuster selon RAM disponible.
    MCTSEngine engine(200'000);

    std::string mode   = (argc > 1) ? argv[1] : "demo";
    int ms_budget      = (argc > 2) ? std::stoi(argv[2]) : 3000;
    int threads        = (argc > 3) ? std::stoi(argv[3]) : 0;
    int ai_player      = (argc > 4) ? std::stoi(argv[4]) : 2;

    if (mode == "perft") {
        run_perft(engine);
    } else if (mode == "hvai") {
        run_human_vs_ai(engine, ai_player, ms_budget, threads);
    } else {
        run_search_demo(engine, ms_budget, threads);
        run_perft(engine);
    }
    return 0;
}
