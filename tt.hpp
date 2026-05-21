#pragma once
#include <memory>
#include <cstdint>
#include <atomic>
#include <vector>

// ─── Clé de hachage Zobrist ──────────────────────────────────────────────────
// 25 cases × 4 états (Empty/P1/P2/Bobail) + 1 bit pour le joueur courant
struct ZobristTable {
    uint64_t pieces[25][4];
    uint64_t side;            // XOR si current_player == 2
    ZobristTable();
};
extern ZobristTable ZOBRIST;

uint64_t zobrist_hash(uint64_t board, int current_player);

// ─── Entrée de table de transposition ────────────────────────────────────────
enum class TTFlag : uint8_t {
    Exact,        // score exact
    LowerBound,   // alpha (fail-low)
    UpperBound    // beta  (fail-high)
};

struct TTEntry {
    uint64_t key;        // clé complète pour vérifier collision
    int      score;
    int8_t   depth;
    TTFlag   flag;
    uint8_t  valid;      // 0 = vide
};

// ─── Table de transposition lock-free ────────────────────────────────────────
// Taille = puissance de 2, accès par (hash & mask)
// On utilise un tableau plat d'atomiques 128 bits émulé via deux uint64_t.
// Pour éviter les dépendances lourdes, on accepte les "collisions silencieuses"
// (stratégie always-replace) qui sont sûres en lecture concurrent.

class TranspositionTable {
public:
    explicit TranspositionTable(size_t size_mb = 64);

    void clear();
    bool probe(uint64_t key, int depth, int alpha, int beta, int& score) const;
    void store(uint64_t key, int depth, int score, TTFlag flag);

private:
    struct alignas(16) Slot {
        std::atomic<uint64_t> packed_key;   // key XOR packed_data
        std::atomic<uint64_t> packed_data;  // score|depth|flag|valid
    };

    static uint64_t pack(int score, int depth, TTFlag flag);
    static void     unpack(uint64_t data, int& score, int& depth, TTFlag& flag, bool& valid);

    std::unique_ptr<Slot[]> table_;
    size_t                  mask_;
    size_t                  size_;
};
