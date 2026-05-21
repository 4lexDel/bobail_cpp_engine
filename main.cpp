#include "bobail.hpp"
#include "engine.hpp"
#include <iostream>
#include <string>
#include <chrono>
#include <thread>

// ─── Affichage d'un mouvement ─────────────────────────────────────────────────
static std::string move_str(const Move& m) {
    auto rc = [](int r, int c) -> std::string {
        return std::string(1, 'A' + c) + std::to_string(r + 1);
    };
    std::string s;
    if (m.has_bobail_move())
        s += "Bobail -> " + rc(m.bob_to_row, m.bob_to_col) + "  ";
    s += "Pion " + rc(m.from_row, m.from_col) + " -> " + rc(m.to_row, m.to_col);
    return s;
}

// ─── Perft récursif avec affichage par profondeur ────────────────────────────
static void run_perft(NegamaxEngine& engine) {
    Position pos = Position::initial();
    std::cout << "\n=== PERFT (exploration exhaustive depuis position initiale) ===\n";
    std::cout << pos.to_string() << "\n";

    for (int d = 1; d <= 6; ++d) {
        auto t0 = std::chrono::steady_clock::now();
        uint64_t count = engine.perft(pos, d);
        auto t1 = std::chrono::steady_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0);
        std::cout << "Perft(" << d << ") = " << count
                  << "  [" << ms.count() << " ms]\n";
        if (ms.count() > 100000) {  // stop si > 100s
            std::cout << "(arrêt : temps limite atteint)\n";
            break;
        }
    }
}

// ─── Demo : meilleur coup depuis la position initiale ────────────────────────
static void run_search_demo(NegamaxEngine& engine) {
    Position pos = Position::initial();
    std::cout << "\n=== RECHERCHE : meilleur coup depuis la position initiale ===\n";
    std::cout << pos.to_string() << "\n";

    std::cout << "-- Iterative Deepening (profondeur max 8, timeout 5s) --\n";
    auto [move, score] = engine.search_iterative(pos, 8, 5000);
    std::cout << "Meilleur coup : " << move_str(move)
              << "  score=" << score << "\n\n";

    // Applique le mouvement et cherche pour l'adversaire
    Position pos2 = apply_move(pos, move);
    std::cout << pos2.to_string() << "\n";
    std::cout << "-- Recherche parallèle (profondeur 8) --\n";
    engine.clear_tt();
    auto [move2, score2] = engine.search_parallel(pos2, 8);
    std::cout << "Réponse : " << move_str(move2)
              << "  score=" << score2 << "\n";
}

// ─── Boucle de jeu Joueur vs IA ──────────────────────────────────────────────
static void run_human_vs_ai(NegamaxEngine& engine, int ai_player, int depth) {
    Position pos = Position::initial();
    std::cout << "\n=== JOUEUR vs IA (IA = joueur " << ai_player
              << ", profondeur " << depth << ") ===\n";

    while (true) {
        std::cout << "\n" << pos.to_string();
        int w = terminal(pos);
        if (w != 0) {
            std::cout << "*** Joueur " << w << " gagne ! ***\n";
            break;
        }
        auto moves = generate_moves(pos);
        if (moves.empty()) {
            std::cout << "*** Pas de mouvement possible – match nul ***\n";
            break;
        }

        Move chosen;
        if (pos.current_player == ai_player) {
            std::cout << "IA réfléchit...\n";
            auto [m, s] = engine.search_parallel(pos, depth);
            chosen = m;
            std::cout << "IA joue : " << move_str(m) << "  (score=" << s << ")\n";
        } else {
            // Affiche les mouvements disponibles
            std::cout << "Mouvements disponibles :\n";
            for (int i = 0; i < (int)moves.size(); ++i)
                std::cout << "  [" << i << "] " << move_str(moves[i]) << "\n";
            std::cout << "Choisissez un numéro : ";
            int idx; std::cin >> idx;
            if (idx < 0 || idx >= (int)moves.size()) idx = 0;
            chosen = moves[idx];
        }
        pos = apply_move(pos, chosen);
    }
}

// ─── Main ─────────────────────────────────────────────────────────────────────
int main(int argc, char* argv[]) {
    std::cout << "╔══════════════════════════════════════════╗\n";
    std::cout << "║   Moteur Bobail – Negamax + TT + MT      ║\n";
    std::cout << "╚══════════════════════════════════════════╝\n";
    std::cout << "Threads disponibles : " << std::thread::hardware_concurrency() << "\n";

    NegamaxEngine engine(256);  // 256 MB TT

    std::string mode = (argc > 1) ? argv[1] : "search";

    if (mode == "perft") {
        run_perft(engine);
    } else if (mode == "hvai") {
        int ai = (argc > 2) ? std::stoi(argv[2]) : 2;
        int depth = (argc > 3) ? std::stoi(argv[3]) : 6;
        run_human_vs_ai(engine, ai, depth);
    } else {
        run_search_demo(engine);
        run_perft(engine);
    }

    return 0;
}
