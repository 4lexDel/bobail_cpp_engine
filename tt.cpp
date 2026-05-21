#include "tt.hpp"
#include <random>
#include <cstring>
#include <memory>

// ─── Zobrist ──────────────────────────────────────────────────────────────────
ZobristTable ZOBRIST;

ZobristTable::ZobristTable() {
    std::mt19937_64 rng(0xDEADBEEFCAFEBABEULL);
    for (int i = 0; i < 25; ++i)
        for (int j = 0; j < 4; ++j)
            pieces[i][j] = rng();
    side = rng();
}

uint64_t zobrist_hash(uint64_t board, int current_player) {
    uint64_t h = 0;
    for (int i = 0; i < 25; ++i) {
        int cell = (board >> (i * 2)) & 3;
        h ^= ZOBRIST.pieces[i][cell];
    }
    if (current_player == 2) h ^= ZOBRIST.side;
    return h;
}

// ─── TranspositionTable ───────────────────────────────────────────────────────
TranspositionTable::TranspositionTable(size_t size_mb) {
    size_t n = (size_mb * 1024 * 1024) / sizeof(Slot);
    size_t p = 1;
    while (p * 2 <= n) p *= 2;
    size_  = p;
    mask_  = p - 1;
    table_ = std::make_unique<Slot[]>(p);
    clear();
}

void TranspositionTable::clear() {
    for (size_t i = 0; i < size_; ++i) {
        table_[i].packed_key .store(0, std::memory_order_relaxed);
        table_[i].packed_data.store(0, std::memory_order_relaxed);
    }
}

uint64_t TranspositionTable::pack(int score, int depth, TTFlag flag) {
    // score : 32 bits, depth : 8 bits, flag : 2 bits, valid : 1 bit
    uint64_t s = static_cast<uint32_t>(score);
    uint64_t d = static_cast<uint8_t>(depth);
    uint64_t f = static_cast<uint8_t>(flag);
    return s | (d << 32) | (f << 40) | (uint64_t(1) << 48);
}

void TranspositionTable::unpack(uint64_t data, int& score, int& depth,
                                TTFlag& flag, bool& valid) {
    valid = (data >> 48) & 1;
    score = static_cast<int>(static_cast<uint32_t>(data));
    depth = static_cast<int8_t>((data >> 32) & 0xFF);
    flag  = static_cast<TTFlag>((data >> 40) & 0x3);
}

bool TranspositionTable::probe(uint64_t key, int depth,
                               int alpha, int beta, int& score) const {
    size_t idx = key & mask_;
    const Slot& s = table_[idx];

    uint64_t data = s.packed_data.load(std::memory_order_relaxed);
    uint64_t k    = s.packed_key .load(std::memory_order_relaxed);

    // Vérifier la clé (XOR avec data pour détecter écriture partielle)
    if ((k ^ data) != key) return false;

    int   stored_score, stored_depth;
    TTFlag stored_flag;
    bool   valid;
    unpack(data, stored_score, stored_depth, stored_flag, valid);

    if (!valid || stored_depth < depth) return false;

    switch (stored_flag) {
        case TTFlag::Exact:
            score = stored_score;
            return true;
        case TTFlag::LowerBound:
            if (stored_score >= beta) { score = stored_score; return true; }
            break;
        case TTFlag::UpperBound:
            if (stored_score <= alpha) { score = stored_score; return true; }
            break;
    }
    return false;
}

void TranspositionTable::store(uint64_t key, int depth, int score, TTFlag flag) {
    size_t idx = key & mask_;
    Slot& s = table_[idx];

    // Stratégie always-replace (simple et efficace pour Bobail)
    uint64_t data = pack(score, depth, flag);
    s.packed_data.store(data, std::memory_order_relaxed);
    s.packed_key .store(key ^ data, std::memory_order_relaxed);
}
