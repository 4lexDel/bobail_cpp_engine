#include "bobail.hpp"
#include <sstream>
#include <stdexcept>

// ─── Directions ──────────────────────────────────────────────────────────────
static constexpr int DR[8] = {-1,-1,-1, 0, 0, 1, 1, 1};
static constexpr int DC[8] = {-1, 0, 1,-1, 1,-1, 0, 1};

static inline bool in_bounds(int r, int c) {
    return r >= 0 && r < N && c >= 0 && c < N;
}

// ─── Position initiale ───────────────────────────────────────────────────────
// P1 (Nord) : ligne 0 colonnes 0-4
// P2 (Sud)  : ligne 4 colonnes 0-4
// Bobail    : (2,2)
Position Position::initial() {
    Position p{};
    Board b = 0;
    for (int c = 0; c < N; ++c) {
        b = set_cell(b, 0, c, Cell::P1);
        b = set_cell(b, 4, c, Cell::P2);
    }
    b = set_cell(b, 2, 2, Cell::Bobail);
    p.board          = b;
    p.bobail_row     = 2;
    p.bobail_col     = 2;
    p.current_player = 1;
    p.first_turn     = true;   // P1 ne déplace pas le Bobail au 1er tour
    return p;
}

// ─── Affichage ────────────────────────────────────────────────────────────────
std::string Position::to_string() const {
    std::ostringstream oss;
    const char* sym[4] = {".", "1", "2", "B"};
    for (int r = 0; r < N; ++r) {
        for (int c = 0; c < N; ++c)
            oss << sym[static_cast<int>(get_cell(board, r, c))] << ' ';
        oss << '\n';
    }
    oss << "Tour : joueur " << current_player;
    if (first_turn) oss << " (1er tour)";
    oss << "  Bobail=(" << bobail_row << ',' << bobail_col << ")\n";
    return oss.str();
}

// ─── Détection fin de partie ─────────────────────────────────────────────────
// P1 gagne si Bobail sur ligne 0 (camp P1) ou Bobail bloqué au début du tour P2
// P2 gagne si Bobail sur ligne 4 (camp P2) ou Bobail bloqué au début du tour P1
int terminal(const Position& pos) {
    int br = pos.bobail_row, bc = pos.bobail_col;

    // Victoire de placement
    if (br == 0) return 1;   // P1 gagne (bobail ramené en ligne 0)
    if (br == 4) return 2;   // P2 gagne (bobail ramené en ligne 4)

    // Victoire par blocage : le joueur courant doit d'abord déplacer le Bobail.
    // Si le Bobail n'a aucune case libre adjacente → l'adversaire gagne.
    if (!pos.first_turn) {
        bool blocked = true;
        for (int d = 0; d < 8; ++d) {
            int nr = br + DR[d], nc = bc + DC[d];
            if (in_bounds(nr, nc) && get_cell(pos.board, nr, nc) == Cell::Empty) {
                blocked = false;
                break;
            }
        }
        if (blocked)
            return (pos.current_player == 1) ? 2 : 1; // l'adversaire gagne
    }
    return 0;
}

// ─── Génération des destinations du Bobail (1 case) ──────────────────────────
static std::vector<std::pair<int,int>> bobail_destinations(const Position& pos) {
    std::vector<std::pair<int,int>> dests;
    int br = pos.bobail_row, bc = pos.bobail_col;
    for (int d = 0; d < 8; ++d) {
        int nr = br + DR[d], nc = bc + DC[d];
        if (in_bounds(nr, nc) && get_cell(pos.board, nr, nc) == Cell::Empty)
            dests.push_back({nr, nc});
    }
    return dests;
}

// ─── Destination d'un pion (glisse jusqu'au bord/obstacle) ───────────────────
static std::optional<std::pair<int,int>> pion_destination(
        const Board& board, int fr, int fc, int dr, int dc) {
    int r = fr + dr, c = fc + dc;
    if (!in_bounds(r, c) || get_cell(board, r, c) != Cell::Empty)
        return std::nullopt;   // au moins une case doit être franchie
    while (true) {
        int nr = r + dr, nc = c + dc;
        if (!in_bounds(nr, nc) || get_cell(board, nr, nc) != Cell::Empty)
            break;
        r = nr; c = nc;
    }
    return std::make_pair(r, c);
}

// ─── Génération complète des mouvements ──────────────────────────────────────
std::vector<Move> generate_moves(const Position& pos) {
    Cell my_cell = (pos.current_player == 1) ? Cell::P1 : Cell::P2;
    std::vector<Move> moves;
    moves.reserve(64);

    // Collecter les positions des pions du joueur courant
    std::vector<std::pair<int,int>> my_pions;
    for (int r = 0; r < N; ++r)
        for (int c = 0; c < N; ++c)
            if (get_cell(pos.board, r, c) == my_cell)
                my_pions.push_back({r, c});

    // Construire les mouvements de pion pour un board donné
    auto add_pion_moves = [&](Board brd, int bob_r, int bob_c) {
        for (auto [fr, fc] : my_pions) {
            for (int d = 0; d < 8; ++d) {
                auto dest = pion_destination(brd, fr, fc, DR[d], DC[d]);
                if (!dest) continue;
                auto [tr, tc] = *dest;
                Move m;
                m.bob_to_row = bob_r; m.bob_to_col = bob_c;
                m.from_row = fr; m.from_col = fc;
                m.to_row   = tr; m.to_col   = tc;
                moves.push_back(m);
            }
        }
    };

    if (pos.first_turn) {
        // Premier tour de P1 : pas de déplacement Bobail
        for (auto [fr, fc] : my_pions) {
            for (int d = 0; d < 8; ++d) {
                auto dest = pion_destination(pos.board, fr, fc, DR[d], DC[d]);
                if (!dest) continue;
                auto [tr, tc] = *dest;
                Move m;
                m.bob_to_row = -1; // pas de dépl. Bobail
                m.from_row = fr; m.from_col = fc;
                m.to_row   = tr; m.to_col   = tc;
                moves.push_back(m);
            }
        }
    } else {
        auto bob_dests = bobail_destinations(pos);
        for (auto [nbr, nbc] : bob_dests) {
            // Board temporaire avec Bobail déplacé
            Board tmp = set_cell(pos.board, pos.bobail_row, pos.bobail_col, Cell::Empty);
            tmp = set_cell(tmp, nbr, nbc, Cell::Bobail);
            add_pion_moves(tmp, nbr, nbc);
        }
        // Si aucun mouvement Bobail dispo : cas edge (ne devrait pas arriver si
        // terminal() a été vérifié), on laisse moves vide.
    }
    return moves;
}

// ─── Application d'un mouvement ──────────────────────────────────────────────
Position apply_move(const Position& pos, const Move& m) {
    Position next = pos;
    Board b = pos.board;

    // Déplacer le Bobail (sauf 1er tour)
    if (m.has_bobail_move()) {
        b = set_cell(b, pos.bobail_row, pos.bobail_col, Cell::Empty);
        b = set_cell(b, m.bob_to_row, m.bob_to_col, Cell::Bobail);
        next.bobail_row = m.bob_to_row;
        next.bobail_col = m.bob_to_col;
    }

    // Déplacer le pion
    Cell pion = get_cell(b, m.from_row, m.from_col);
    b = set_cell(b, m.from_row, m.from_col, Cell::Empty);
    b = set_cell(b, m.to_row,   m.to_col,   pion);

    next.board = b;
    next.current_player = (pos.current_player == 1) ? 2 : 1;
    next.first_turn = false;
    return next;
}

// ─── Heuristique d'évaluation ─────────────────────────────────────────────────
// Du point de vue du joueur courant (score positif = bon pour lui)
int evaluate(const Position& pos) {
    // Distance Manhattan du Bobail aux lignes cibles
    int br = pos.bobail_row;
    int dist_p1 = br;       // P1 veut br=0
    int dist_p2 = (N-1) - br;  // P2 veut br=4

    int bob_score;  // positif pour P1
    if (pos.current_player == 1)
        bob_score = (dist_p2 - dist_p1) * 100;
    else
        bob_score = (dist_p1 - dist_p2) * 100;

    // Mobilité : nombre de destinations Bobail
    int bob_mob = 0;
    for (int d = 0; d < 8; ++d) {
        int nr = br + DR[d], nc = pos.bobail_col + DC[d];
        if (in_bounds(nr, nc) && get_cell(pos.board, nr, nc) == Cell::Empty)
            ++bob_mob;
    }
    // Joueur courant veut maximiser la mobilité du Bobail quand c'est son tour
    int mob_score = bob_mob * 10;

    return bob_score + mob_score;
}
