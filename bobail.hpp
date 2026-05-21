#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>

// ─── Plateau 5×5 ────────────────────────────────────────────────────────────
//  Lignes 0..4, Colonnes 0..4
//  Joueur 1 (Nord) démarre ligne 0, Joueur 2 (Sud) démarre ligne 4
//  Bobail : pion neutre, position initiale (2,2)

static constexpr int N = 5;

enum class Cell : uint8_t {
    Empty  = 0,
    P1     = 1,   // Joueur 1
    P2     = 2,   // Joueur 2
    Bobail = 3
};

// Représentation compacte : 2 bits/case → 50 bits → tient dans uint64_t
// bits [2i .. 2i+1] pour la case i = row*5 + col
using Board = uint64_t;

inline Cell get_cell(Board b, int row, int col) {
    int idx = row * N + col;
    return static_cast<Cell>((b >> (idx * 2)) & 3);
}

inline Board set_cell(Board b, int row, int col, Cell v) {
    int idx = row * N + col;
    b &= ~(uint64_t(3) << (idx * 2));   // Set to Empty (00)
    b |=  (uint64_t(static_cast<uint8_t>(v)) << (idx * 2));  // Set to v using OR
    return b;
}

// ─── Position de jeu ────────────────────────────────────────────────────────
// Le Bobail est toujours retrouvé par scan ; on cache sa position pour perf.
struct Position {
    Board board;
    int   bobail_row, bobail_col;
    int   current_player;   // 1 ou 2
    bool  first_turn;       // le 1er tour du joueur 1 (pas de déplacement Bobail)

    static Position initial();
    std::string to_string() const;
};

// ─── Mouvement ───────────────────────────────────────────────────────────────
struct Move {
    // Phase 1 : déplacement du Bobail (skip si first_turn)
    int bob_to_row = -1, bob_to_col = -1;
    // Phase 2 : déplacement d'un pion
    int from_row, from_col;
    int to_row,   to_col;

    bool has_bobail_move() const { return bob_to_row != -1; }
};

// ─── Résultat de terminal ────────────────────────────────────────────────────
static constexpr int SCORE_WIN  =  1'000'000;
static constexpr int SCORE_LOSS = -1'000'000;
static constexpr int SCORE_DRAW =  0;

// ─── Génération de mouvements ────────────────────────────────────────────────
std::vector<Move> generate_moves(const Position& pos);

// ─── Application d'un mouvement ──────────────────────────────────────────────
Position apply_move(const Position& pos, const Move& m);

// ─── Évaluation heuristique ──────────────────────────────────────────────────
int evaluate(const Position& pos);

// ─── Détection fin de partie ─────────────────────────────────────────────────
// Retourne 0 = pas terminé, 1 = P1 gagne, 2 = P2 gagne
int terminal(const Position& pos);
