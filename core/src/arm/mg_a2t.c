/*
 * ARM-state code rewritten in Thumb-2 where it stands: docs/ARM-TO-THUMB.md.
 *
 * Windows Phone 8.1 does not keep a thread in ARM state: interrupted there, it comes back in Thumb state and decodes the
 * rest as Thumb. So every ARM function that can be found is rewritten as the library loads. Each instruction keeps its
 * place and its four bytes: the return addresses, the unwinder's tables and the literals beside the code stay right. One
 * that has no Thumb-2 form of four bytes becomes a branch to a piece of the library's island.
 *
 * A function's own address stays an ARM address, as every pointer to it, symbol and `blx` says. Its first two words become
 * what a PLT entry is made (arm/mg_patch.c): `ldr pc, [pc, #-4]` and the address of a piece in Thumb, which does the two
 * instructions that were there and goes on at the third. No caller and no pointer needs changing.
 *
 * What is code is found by following it from where it is entered. A function in which anything is not understood is left
 * as it was, and counted.
 */
#include "mg_a2t.h"

enum { F_INSN = 1, F_DATA = 2, F_TARGET = 4, F_ENTRY = 8, F_BAD = 16, F_NORETURN = 32, F_QUEUED = 64, F_TABLE = 128 };

/* ---------------------------------------------------------------- writing Thumb */

typedef struct em {
    mg_a2t *t;
    u16 h[96];
    int n;
    u32 at;              /* where h[0] will be */
    bool bad;            /* not understood */
    bool far_;           /* a branch did not reach where it had to */
    int nabs;
    int abs_at[4];       /* halfword indices of words with an address of the library's own */
    bool falls;          /* goes on at the next instruction */
    int nsvc, svc_at[2];  /* an entry piece may hold two system calls */
    const u8 *flags;     /* per word of [lo, hi), or NULL */
    const struct entry *ent;     /* the functions rewritten, by address */
    u32 nent;
} em;

/* A function's first two words hold its jump: what they were is in a piece, the second at `second` in it (0: not code). */
typedef struct entry { u32 at, piece, second; } entry;

/* Where the Thumb code for the instruction of address v now is. */
static u32 moved(const em *e, u32 v)
{
    u32 lo = 0, hi = e->nent;
    while (lo < hi) {
        const u32 mid = lo + (hi - lo) / 2;
        if (e->ent[mid].at == v) return e->ent[mid].piece;
        if (e->ent[mid].at + 4 == v) return e->ent[mid].second ? e->ent[mid].piece + e->ent[mid].second : v;
        if (e->ent[mid].at < v) lo = mid + 1; else hi = mid;
    }
    return v;
}

static void e16(em *e, u32 h)
{
    if (e->n >= 92) { e->bad = true; return; }
    e->h[e->n++] = (u16)h;
}
static void e32(em *e, u32 w) { e16(e, w >> 16); e16(e, w & 0xFFFF); }
static u32 here(const em *e) { return e->at + (u32)e->n * 2; }

static bool enc_b(u32 from, u32 to, bool link, u32 *w)
{
    i32 off = (i32)(to - (from + 4));
    u32 s, j1, j2;
    if (off < -(1 << 24) || off >= (1 << 24) || (off & 1)) return false;
    s = (u32)off >> 31;
    j1 = ((((u32)off >> 23) & 1) ^ 1) ^ s;
    j2 = ((((u32)off >> 22) & 1) ^ 1) ^ s;
    *w = 0xF0000000u | s << 26 | (((u32)off >> 12) & 0x3FF) << 16 | (link ? 0xD000u : 0x9000u) | j1 << 13 | j2 << 11 | (((u32)off >> 1) & 0x7FF);
    return true;
}
static bool enc_bcc(u32 cond, u32 from, u32 to, u32 *w)
{
    i32 off = (i32)(to - (from + 4));
    if (off < -(1 << 20) || off >= (1 << 20)) return false;
    *w = 0xF0008000u | ((u32)off >> 31) << 26 | cond << 22 | (((u32)off >> 12) & 0x3F) << 16 | (((u32)off >> 18) & 1) << 13 |
         (((u32)off >> 19) & 1) << 11 | (((u32)off >> 1) & 0x7FF);
    return true;
}

/* ldr.w pc, [pc, #0 or 2] ; (nop) ; .word an address: anywhere, in either state (bit 0). */
static void e_jump_abs(em *e, u32 value)
{
    if (here(e) & 2) e16(e, 0xBF00);
    e32(e, 0xF8DFF000u);
    if (e->nabs < 4) e->abs_at[e->nabs++] = e->n;
    e16(e, value & 0xFFFF);
    e16(e, value >> 16);
}
/* To Thumb code at v. */
static void e_jump(em *e, u32 v)
{
    u32 w;
    if (enc_b(here(e), v, false, &w)) e32(e, w);
    else e_jump_abs(e, (e->t->load + v) | 1);
}
static void e_movw(em *e, u32 rd, u32 x) { e32(e, 0xF2400000u | (x >> 11 & 1) << 26 | (x >> 12 & 15) << 16 | (x >> 8 & 7) << 12 | rd << 8 | (x & 255)); }
static void e_movt(em *e, u32 rd, u32 x) { e_movw(e, rd, x); e->h[e->n - 2] |= 0x80; }
static void e_const(em *e, u32 rd, u32 x)
{
    e_movw(e, rd, x & 0xFFFF);
    if (x >> 16) e_movt(e, rd, x >> 16);
}
/* rd = the address v (bit 0 as it is in v): no flags. Always of one length. */
static void e_lea(em *e, u32 rd, u32 v)
{
    u32 x = v - (here(e) + 8 + 4);
    e_movw(e, rd, x & 0xFFFF);
    e_movt(e, rd, x >> 16);
    e16(e, 0x4478 | (rd & 8) << 4 | (rd & 7));          /* add rd, pc */
}

/* A modified immediate of Thumb-2's: its 12 bits, or -1. */
static i32 t_imm(u32 x)
{
    u32 b = x & 255, r;
    if (x < 256) return (i32)x;
    if (x == (b | b << 16)) return (i32)(0x100 | b);
    if (x == b * 0x01010101u) return (i32)(0x300 | b);
    if (!(x & 0x00FF00FFu) && (x >> 24) == ((x >> 8) & 255)) return (i32)(0x200 | x >> 24);
    for (r = 8; r < 32; r++) {
        const u32 v = x << r | x >> (32 - r);             /* x = v ror r */
        if (v < 256 && v >= 128) return (i32)(r << 7 | (v & 127));
    }
    return -1;
}
/* The same without the repeated forms, whose carry is not an ARM immediate's. */
static i32 t_imm_c(u32 x) { i32 i = t_imm(x); return i >= 0x100 && i < 0x400 ? -1 : i; }

/* op rd, rn, #imm (12 bits as t_imm gives) and op rd, rn, rm, <shift>. `op` is Thumb-2's. */
enum { T_AND = 0, T_BIC = 1, T_ORR = 2, T_ORN = 3, T_EOR = 4, T_ADD = 8, T_ADC = 10, T_SBC = 11, T_SUB = 13, T_RSB = 14 };
static void e_dpi(em *e, u32 op, u32 s, u32 rd, u32 rn, u32 i)
{
    e32(e, 0xF0000000u | (i >> 11 & 1) << 26 | op << 21 | s << 20 | rn << 16 | (i >> 8 & 7) << 12 | rd << 8 | (i & 255));
}
static void e_dpr(em *e, u32 op, u32 s, u32 rd, u32 rn, u32 rm, u32 type, u32 amount)
{
    e32(e, 0xEA000000u | op << 21 | s << 20 | rn << 16 | (amount >> 2 & 7) << 12 | rd << 8 | (amount & 3) << 6 | type << 4 | rm);
}
static void e_mov(em *e, u32 rd, u32 rm) { e16(e, 0x4600 | (rd & 8) << 4 | rm << 3 | (rd & 7)); }
/* rd = rn +- x, no flags. */
static void e_addk(em *e, u32 rd, u32 rn, i32 x)
{
    const u32 sub = x < 0, a = sub ? (u32)-x : (u32)x;
    if (!a) { if (rd != rn) e_mov(e, rd, rn); return; }
    if (a < 4096) e32(e, (sub ? 0xF2A00000u : 0xF2000000u) | (a >> 11) << 26 | rn << 16 | (a >> 8 & 7) << 12 | rd << 8 | (a & 255));
    else if (t_imm(a) >= 0) e_dpi(e, sub ? T_SUB : T_ADD, 0, rd, rn, (u32)t_imm(a));
    else e->bad = true;
}
/* word loads and stores of [rn, #x], -255..4095 */
static void e_mem(em *e, bool load, u32 rt, u32 rn, i32 x)
{
    if (x >= 0 && x < 4096) e32(e, 0xF8C00000u | (u32)load << 20 | rn << 16 | rt << 12 | (u32)x);
    else if (x < 0 && x > -256) e32(e, 0xF8400C00u | (u32)load << 20 | rn << 16 | rt << 12 | (u32)-x);
    else e->bad = true;
}

/* Registers an instruction does not use, kept on the stack while a piece works in them. */
typedef struct scr { u32 mask; int bias; } scr;
static u32 pick(u32 used, u32 *mask)
{
    static const u8 order[] = { 0, 1, 2, 3, 4, 5, 6, 7, 12, 14, 8, 9, 10, 11 };
    int i;
    for (i = 0; i < 14; i++)
        if (!((used | *mask) & 1u << order[i])) { *mask |= 1u << order[i]; return order[i]; }
    return 0;
}
static int count_bits(u32 m) { int n = 0; for (; m; m &= m - 1) n++; return n; }
static void e_push(em *e, scr *s)
{
    if (!s->mask) return;
    s->bias = 4 * count_bits(s->mask);
    if (s->bias == 4) {
        u32 r = 0;
        while (!(s->mask >> r & 1)) r++;
        e32(e, 0xF84D0D04u | r << 12);
    } else e32(e, 0xE92D0000u | s->mask);
}
static void e_pop(em *e, scr *s)
{
    if (!s->mask) return;
    if (s->bias == 4) {
        u32 r = 0;
        while (!(s->mask >> r & 1)) r++;
        e32(e, 0xF85D0B04u | r << 12);
    } else e32(e, 0xE8BD0000u | s->mask);
}

static u32 rol(u32 x, u32 r) { return r ? x << r | x >> (32 - r) : x; }
static u32 a_imm(u32 w) { return rol(w & 255, (32 - 2 * (w >> 8 & 15)) & 31); }
static u32 rd32(const mg_a2t *t, u32 v) { return mg_rd32(t->base + v); }

/* A branch of the original's to v: what v is now (`thumb`), or an address for ldr pc. */
static u8 flag_at(const em *e, u32 v) { return e->flags && v >= e->t->lo && v < e->t->hi ? e->flags[(v - e->t->lo) >> 2] : F_INSN; }
static bool is_plt(const mg_a2t *t, u32 v) { return v >= t->lo && v + 8 <= t->hi && rd32(t, v) == 0xE51FF004u; }
/* (A function's first words are written last, its piece's address kept here while they are not.) */
static void e_goto(em *e, u32 v)
{
    const u8 f = flag_at(e, v);
    if (v & 3) { e->bad = true; return; }
    if (moved(e, v) != v) e_jump(e, moved(e, v));
    else if ((f & F_INSN) && !(f & F_ENTRY)) e_jump(e, v);
    else e_jump_abs(e, e->t->load + v);                   /* in ARM state, to the one instruction there */
}

/* ---------------------------------------------------------------- one instruction */

/* rd = rn <op> (rm shifted by a constant), any registers but pc, sp read as it was before the piece's push. */
static u32 no_sp(em *e, u32 r, const scr *s, u32 tmp)
{
    if (r != 13) return r;
    e_addk(e, tmp, 13, s->bias);
    return tmp;
}

/* add/sub/and/bic with sp the result and no form of their own: worked out beside the stack, the scratch registers moved to its new top. */
static void set_sp(em *e, u32 from, u32 s1, u32 s2, bool down)
{
    /* from = the new sp in s1's place; [sp] = {s1, s2} as they were (s1 < s2) */
    (void)from;
    e_addk(e, s1, s1, -8);
    if (down) {
        e_mem(e, true, s2, 13, 0); e_mem(e, false, s2, s1, 0);
        e_mem(e, true, s2, 13, 4); e_mem(e, false, s2, s1, 4);
    } else {
        e_mem(e, true, s2, 13, 4); e_mem(e, false, s2, s1, 4);
        e_mem(e, true, s2, 13, 0); e_mem(e, false, s2, s1, 0);
    }
    e_mov(e, 13, s1);
    e32(e, 0xE8BD0000u | 1u << s1 | 1u << s2);
}

static const u8 t_op[16] = { T_AND, T_EOR, T_SUB, T_RSB, T_ADD, T_ADC, T_SBC, 0xFF, T_AND, T_EOR, T_SUB, T_ADD, T_ORR, T_ORR, T_BIC, T_ORN };
#define LOGICAL(op) ((0xF303u >> (op)) & 1)

static void do_dp(em *e, u32 w, u32 v)
{
    const u32 op = w >> 21 & 15, s = w >> 20 & 1;
    const bool imm = w >> 25 & 1, regshift = !imm && (w >> 4 & 1), test = op >= 8 && op < 12, move = op == 13 || op == 15;
    u32 rn = w >> 16 & 15, rd = w >> 12 & 15, rm = w & 15, rs = w >> 8 & 15, type = w >> 5 & 3, amount = w >> 7 & 31, used = 0, x = 0;
    scr sc = { 0, 0 };
    u32 a = 16, b = 16, c = 16;
    i32 ti = -1;
    bool operand_done = false;
    if (test && rd) { e->bad = true; return; }           /* (the old forms with P) */
    if (move && rn) { e->bad = true; return; }
    if (regshift && (rm == 15 || rs == 15 || rd == 15 || rn == 15 || rs == 13 || rm == 13 || rn == 13 || rd == 13)) { e->bad = true; return; }
    if (imm) {
        x = a_imm(w);
        ti = s && LOGICAL(op) ? t_imm_c(x) : t_imm(x);
        /* A logical operation's carry: a rotated ARM immediate sets it, and so do only Thumb-2's rotated ones. */
        if (s && LOGICAL(op) && (w >> 8 & 15) && ti < 0x400) ti = -1;
    }
    if (rd == 15 && !test) {
        if (s) { e->bad = true; return; }
        e->falls = false;
        if (op == 13 && !imm && !(w & 0xFF0)) {
            if (rm == 15) { e->bad = true; return; }
            e16(e, 0x4700 | rm << 3);
            return;
        }
        /* pc = the sum of pc and constants. */
        if (imm && rn == 15 && (op == 4 || op == 2)) { e_goto(e, op == 4 ? v + 8 + x : v + 8 - x); return; }
        if (op != 4 || imm || regshift) { e->bad = true; return; }
        /*
         * add pc, rn, rm: a table's jump, or a linker's jump to a far function (its constant is known: flow() sees to it).
         * In a table's jump the target is in this function: Thumb now. Else it is of the state bit 0 says.
         */
        used = 1u << rm | (rn < 15 ? 1u << rn : 0);
        if (rm == 13 || rn == 13) { e->bad = true; return; }
        a = pick(used, &sc.mask);
        b = pick(used, &sc.mask);
        e_push(e, &sc);
        if (rn == 15 || rm == 15) e_lea(e, a, v + 8);
        if (rn == 15 && rm == 15) { e->bad = true; return; }
        if (rm == 15 && amount) { e->bad = true; return; }
        if (type && !amount) { e->bad = true; return; }
        e_dpr(e, T_ADD, 0, a, rn == 15 ? a : rn, rm == 15 ? a : rm, type, amount);
        if (flag_at(e, v) & F_TABLE) e_dpi(e, T_ORR, 0, a, a, 1);
        {   /* the slot of the higher register holds the jump's address, and pc takes it */
            const u32 lo_ = a < b ? a : b, hi_ = a < b ? b : a;
            /* lo_ and hi_ both come back: hi_'s first, by hand */
            if (a == hi_) { e_mov(e, lo_, a); }
            e_mem(e, true, hi_, 13, 4);
            e_mem(e, false, lo_, 13, 4);
            e32(e, 0xE8BD8000u | 1u << lo_);
        }
        return;
    }
    if (rn == 15 && imm && !s && (op == 4 || op == 2)) {
        /* an address: a label's, or the return address of a call made by hand */
        u32 to = op == 4 ? v + 8 + x : v + 8 - x;
        if (rd == 14 && to < e->t->hi && to >= e->t->lo && (flag_at(e, to) & F_INSN)) to = moved(e, to) | 1;
        if (rd == 13) { e->bad = true; return; }
        {
            const u32 pc = (here(e) + 4) & ~3u;
            i32 d = (i32)(to - pc);
            if (d > -4096 && d < 4096) e32(e, (d < 0 ? 0xF2AF0000u : 0xF20F0000u) | (((u32)(d < 0 ? -d : d)) >> 11 & 1) << 26 | (((u32)(d < 0 ? -d : d)) >> 8 & 7) << 12 | rd << 8 | ((u32)(d < 0 ? -d : d) & 255));
            else e_lea(e, rd, to);
        }
        return;
    }
    if (op == 13 && !imm && !regshift && !(w & 0xFF0) && !s) {
        if (rm == 15) {      /* mov lr, pc before a jump: a call's return address */
            if (rd == 13) { e->bad = true; return; }
            e_lea(e, rd, rd == 14 ? moved(e, v + 8) | 1 : v + 8);
        } else e_mov(e, rd, rm);
        return;
    }
    if (move && !regshift && rd == 13) { e->bad = true; return; }
    if (move && imm && ti < 0 && !s) { e_const(e, rd, op == 15 ? ~x : x); return; }
    if (move && imm && ti >= 0) { e_dpi(e, t_op[op], s, rd, 15, (u32)ti); return; }
    /* add and sub of sp, and what Thumb-2 has as it is */
    if (!regshift && op != 7) {
        const bool sp_ok = op == 4 || op == 2 || op == 10 || op == 11;
        bool ok = rn != 15 && (imm ? ti >= 0 : rm != 15 && rm != 13);
        if (move) ok = ok || (!imm && rm < 13);
        if (rn == 13 && !move && !sp_ok) ok = false;
        if (rn == 13 && !imm && (type || amount > 3) && rd == 13 && !test) ok = false;
        if (rd == 13 && !test && !(sp_ok && rn == 13)) ok = false;
        if (ok) {
            const u32 trd = test ? 15 : rd, trn = move ? 15 : rn;
            if (imm) e_dpi(e, t_op[op], s | (u32)test, trd, trn, (u32)ti);
            else e_dpr(e, t_op[op], s | (u32)test, trd, trn, rm, type, amount);
            return;
        }
    }
    if (rd == 13 && !test && s) { e->bad = true; return; }
    /* In a piece, with registers of its own. */
    if (!move && rn < 13) used |= 1u << rn;
    if (!imm && rm < 13) used |= 1u << rm;
    if (!move && rn == 14) used |= 1u << 14;
    if (!imm && rm == 14) used |= 1u << 14;
    if (regshift) used |= 1u << rs;
    if (!test && rd != 13) used |= 1u << rd;
    if (!test && rd == 13) {
        /* two, in ascending order: a the new sp */
        u32 q;
        a = pick(used, &sc.mask);
        b = pick(used, &sc.mask);
        if (a > b) { q = a; a = b; b = q; }
        e_push(e, &sc);
        if (op != 4 && op != 2 && op != 0 && op != 14) { e->bad = true; return; }
        if (!imm && (rm == 13 || rm == 15)) { e->bad = true; return; }
        if (rn == 15) { e->bad = true; return; }
        if (imm && ti < 0) { e->bad = true; return; }
        rn = no_sp(e, rn, &sc, a);
        if (imm) e_dpi(e, t_op[op], 0, a, rn, (u32)ti);
        else e_dpr(e, t_op[op], 0, a, rn, rm, type, amount);
        set_sp(e, a, a, b, op == 0 || op == 14 || (op == 2 && (w >> 16 & 15) == 13));
        return;
    }
    {
        const bool need_n = !move && (rn == 13 || rn == 15), need_m = !imm && (rm == 13 || rm == 15);
        const bool need_op = regshift ? op != 13 : imm ? ti < 0 || op == 7 : op == 7 && (type || amount);
        if (need_n) a = pick(used, &sc.mask);
        if (need_m) b = pick(used, &sc.mask);
        if (need_op) c = pick(used, &sc.mask);
        e_push(e, &sc);
        if (need_n) { if (rn == 15) e_lea(e, a, v + 8); else e_addk(e, a, 13, sc.bias); rn = a; }
        if (need_m) { if (rm == 15) e_lea(e, b, v + 8); else e_addk(e, b, 13, sc.bias); rm = b; }
        if (imm && need_op) {
            /* the immediate in a register; where the flags are a logical operation's, its carry as the shifter's */
            if (s && LOGICAL(op) && (w >> 8 & 15)) { e_const(e, c, rol(x, 1)); type = 3; amount = 1; }
            else { e_const(e, c, x); type = 0; amount = 0; }
            rm = c;
            operand_done = true;
        } else if (need_op) {
            const bool fl = LOGICAL(op) && s;
            if (regshift) e32(e, 0xFA00F000u | type << 21 | (u32)fl << 20 | rm << 16 | c << 8 | rs);
            else e_dpr(e, T_ORR, 0, c, 15, rm, type, amount);
            rm = c;
            type = amount = 0;
            operand_done = true;
        }
        if (regshift && op == 13) {
            e32(e, 0xFA00F000u | type << 21 | s << 20 | rm << 16 | rd << 8 | rs);
        } else {
            const u32 trd = test ? 15 : rd, trn = move ? 15 : rn;
            if (op == 7) e_dpr(e, T_SBC, s, trd, rm, trn, 0, 0);
            else if (imm && !operand_done) e_dpi(e, t_op[op], s | (u32)test, trd, trn, (u32)ti);
            else e_dpr(e, t_op[op], s | (u32)test, trd, trn, rm, type, amount);
        }
        e_pop(e, &sc);
    }
}

/* One load or store of a word, byte, halfword or pair, by its kind. */
typedef struct mem { bool load; u32 op; bool pair; } mem;       /* op: Thumb-2's first halfword without the form: F840 (str)... */

static void e_acc(em *e, const mem *m, u32 rt, u32 rn, i32 x)
{
    if (m->pair) {
        const u32 a = (u32)(x < 0 ? -x : x);
        if ((a & 3) || a > 1020) { e->bad = true; return; }
        e32(e, 0xE9400000u | (u32)m->load << 20 | (u32)(x >= 0) << 23 | rn << 16 | rt << 12 | (rt + 1) << 8 | a >> 2);
    } else if (x >= 0 && x < 4096) e32(e, (m->op | 0x80) << 16 | rn << 16 | rt << 12 | (u32)x);
    else if (x < 0 && x > -256) e32(e, m->op << 16 | rn << 16 | rt << 12 | 0xC00 | (u32)-x);
    else e->bad = true;
}
static bool acc_fits(const mem *m, i32 x) { return m->pair ? !(x & 3) && x >= -1020 && x <= 1020 : x > -256 && x < 4096; }

static void do_mem(em *e, const mem *m, u32 w, u32 v, bool reg, u32 imm, u32 type, u32 amount)
{
    const bool p = w >> 24 & 1, up = w >> 23 & 1, wb = !p || (w >> 21 & 1);
    u32 rn = w >> 16 & 15, rt = w >> 12 & 15, rm = w & 15, used, a, b;
    const i32 x = up ? (i32)imm : -(i32)imm;
    scr sc = { 0, 0 };
    if (m->pair && ((rt & 1) || rt >= 12)) { e->bad = true; return; }
    if (rt == 15 && (!m->load || (m->op != 0xF850))) { e->bad = true; return; }
    if (rt == 13 && (m->op != 0xF850 && m->op != 0xF840)) { e->bad = true; return; }
    if (reg && (rm == 15 || rm == 13)) { e->bad = true; return; }
    if (wb && (rn == 15 || (rn == rt && !(rn == 13 && 0)) || (m->pair && rn == rt + 1))) { e->bad = true; return; }
    if (rt == 15) e->falls = false;
    if (rn == 15) {
        /* a literal, or a table by pc */
        const u32 to = v + 8 + (u32)x, pc = (here(e) + 4) & ~3u;
        const i32 d = (i32)(to - pc);
        if (!reg && !m->pair && d > -4096 && d < 4096) {
            e32(e, (m->op & 0xFF7F) << 16 | (u32)(d >= 0) << 23 | 0xF0000u | rt << 12 | (u32)(d < 0 ? -d : d));
            return;
        }
        if (!reg && m->pair && acc_fits(m, d)) { e_acc(e, m, rt, 15, d); return; }
        if (!reg && m->load && rt < 13) { e_lea(e, rt, to); e_acc(e, m, rt, rt, 0); return; }
        if (!m->load || rt == 13) { e->bad = true; return; }
        used = (rt < 15 ? 1u << rt : 0) | (reg ? 1u << rm : 0) | (m->pair ? 2u << rt : 0);
        if (reg && m->pair) { e->bad = true; return; }
        a = pick(used, &sc.mask);
        b = rt == 15 ? pick(used, &sc.mask) : 0;
        e_push(e, &sc);
        e_lea(e, a, reg ? v + 8 : to);
        if (reg) {
            if (up) e_dpr(e, T_ADD, 0, a, a, rm, type, amount);
            else e_dpr(e, T_SUB, 0, a, a, rm, type, amount);
        }
        if (rt == 15) {
            const u32 lo_ = a < b ? a : b, hi_ = a < b ? b : a;
            e_mem(e, true, a, a, 0);
            if (flag_at(e, v) & F_TABLE) e_dpi(e, T_ORR, 0, a, a, 1);
            if (a == hi_) e_mov(e, lo_, a);
            e_mem(e, true, hi_, 13, 4);
            e_mem(e, false, lo_, 13, 4);
            e32(e, 0xE8BD8000u | 1u << lo_);
        } else {
            e_acc(e, m, rt, a, 0);
            e_pop(e, &sc);
        }
        return;
    }
    if (!reg) {
        if (!wb && acc_fits(m, x)) { e_acc(e, m, rt, rn, x); return; }
        if (wb && m->pair && acc_fits(m, x)) {
            const u32 q = (u32)(x < 0 ? -x : x);
            e32(e, 0xE8600000u | (u32)p << 24 | (u32)up << 23 | (u32)m->load << 20 | rn << 16 | rt << 12 | (rt + 1) << 8 | q >> 2);
            return;
        }
        if (wb && !m->pair && imm < 256) { e32(e, m->op << 16 | rn << 16 | rt << 12 | 0x900 | (u32)p << 10 | (u32)up << 9 | imm); return; }
        if (wb && p) { e_addk(e, rn, rn, x); e_acc(e, m, rt, rn, 0); return; }
        if (wb && rt != 15) { e_acc(e, m, rt, rn, 0); e_addk(e, rn, rn, x); return; }
        if (!wb && m->load && rt < 13) { e_addk(e, rt, rn, x); e_acc(e, m, rt, rt, 0); return; }
        if (rt == 15 || wb) { e->bad = true; return; }
        used = 1u << rn | 1u << rt | (m->pair ? 2u << rt : 0);
        if (rt == 13) { e->bad = true; return; }
        a = pick(used, &sc.mask);
        e_push(e, &sc);
        e_addk(e, a, rn, rn == 13 ? x + sc.bias : x);
        e_acc(e, m, rt, a, 0);
        e_pop(e, &sc);
        return;
    }
    if (!wb && up && !type && amount < 4 && !m->pair) { e32(e, m->op << 16 | rn << 16 | rt << 12 | amount << 4 | rm); return; }
    if (wb) {
        if (rn == 13 && (type || amount > 3 || !m->load)) { if (type || amount > 3) { e->bad = true; return; } }
        if (rm == rn) { e->bad = true; return; }
        if (p) { e_dpr(e, up ? T_ADD : T_SUB, 0, rn, rn, rm, type, amount); e_acc(e, m, rt, rn, 0); return; }
        if (rt == 15) { e->bad = true; return; }
        if (!m->load || (rt != rm && !(m->pair && rt + 1 == rm))) {
            e_acc(e, m, rt, rn, 0);
            e_dpr(e, up ? T_ADD : T_SUB, 0, rn, rn, rm, type, amount);
            return;
        }
        if (rn == 13) { e->bad = true; return; }
        used = 1u << rn | 1u << rt | 1u << rm | (m->pair ? 2u << rt : 0);
        a = pick(used, &sc.mask);
        e_push(e, &sc);
        e_mov(e, a, rn);
        e_dpr(e, up ? T_ADD : T_SUB, 0, rn, rn, rm, type, amount);
        e_acc(e, m, rt, a, 0);
        e_pop(e, &sc);
        return;
    }
    if (rt == 13) { e->bad = true; return; }
    used = 1u << rn | 1u << rm | (rt < 15 ? 1u << rt : 0) | (m->pair ? 2u << rt : 0);
    a = pick(used, &sc.mask);
    b = rt == 15 ? pick(used, &sc.mask) : 0;
    e_push(e, &sc);
    rn = no_sp(e, rn, &sc, a);
    e_dpr(e, up ? T_ADD : T_SUB, 0, a, rn, rm, type, amount);
    if (rt == 15) {
        const u32 lo_ = a < b ? a : b, hi_ = a < b ? b : a;
        e_mem(e, true, a, a, 0);
        if (flag_at(e, v) & F_TABLE) e_dpi(e, T_ORR, 0, a, a, 1);
        if (a == hi_) e_mov(e, lo_, a);
        e_mem(e, true, hi_, 13, 4);
        e_mem(e, false, lo_, 13, 4);
        e32(e, 0xE8BD8000u | 1u << lo_);
        return;
    }
    e_acc(e, m, rt, a, 0);
    e_pop(e, &sc);
}

static void do_ldm(em *e, u32 w)
{
    const bool p = w >> 24 & 1, up = w >> 23 & 1, wb = w >> 21 & 1, load = w >> 20 & 1;
    const u32 rn = w >> 16 & 15, list = w & 0xFFFF;
    const int n = count_bits(list);
    i32 off;
    int r, k;
    if ((w >> 22 & 1) || !list || rn == 15 || (!load && (list & 0x8000))) { e->bad = true; return; }
    if (wb && (list >> rn & 1) && !(rn == 13 && !load && !up && p)) { e->bad = true; return; }
    if (load && (list & 0x8000)) e->falls = false;
    if (p != up && n > 1 && !(list & 0x2000) && (list & 0xC000) != 0xC000) {
        e32(e, (up ? 0xE8800000u : 0xE9000000u) | (u32)wb << 21 | (u32)load << 20 | rn << 16 | list);
        return;
    }
    if (n == 1 && p != up) {
        for (r = 0; !(list >> r & 1); r++) { }
        if (wb) e32(e, 0xF8400000u | (u32)load << 20 | rn << 16 | (u32)r << 12 | (up ? 0xB04 : 0xD04));
        else e_mem(e, load, (u32)r, rn, up ? 0 : -4);
        return;
    }
    /* A register at a time: rn itself last of those loaded, pc after everything. */
    if (load && (list >> rn & 1) && (list & 0x8000)) { e->bad = true; return; }
    if (rn == 13 && (list & 0x2000)) {
        /* push {.., sp, ..} (libgcc's 64-bit division): sp's value from before, by a register that is put back after. */
        scr sc = { 0, 0 };
        u32 q;
        if (load || !wb || up || !p) { e->bad = true; return; }
        q = pick(list | 1u << 13, &sc.mask);
        if (!sc.mask) { e->bad = true; return; }
        e_addk(e, 13, 13, -4 * n - 8);
        e_mem(e, false, q, 13, 0);
        e_addk(e, q, 13, 4 * n + 8);
        for (r = 0, k = 0; r < 16; r++)
            if (list >> r & 1) { e_mem(e, false, r == 13 ? q : (u32)r, 13, 8 + 4 * k); k++; }
        e_mem(e, true, q, 13, 0);
        e_addk(e, 13, 13, 8);
        return;
    }
    if (rn == 13 && !up && !wb && !load) { /* below sp, as the original wrote */ }
    off = up ? (p ? 4 : 0) : (p ? -4 * n : -4 * n + 4);
    if (rn == 13 && wb && !load) {
        /* the room first, then the words above it */
        if (up) { e->bad = true; return; }
        e_addk(e, 13, 13, -4 * n);
        for (r = 0, k = 0; r < 16; r++)
            if (list >> r & 1) { e_mem(e, false, (u32)r, 13, off + 4 * n + 4 * k); k++; }
        return;
    }
    {
        i32 pcoff = 0, rnoff = 0;
        for (r = 0, k = 0; r < 16; r++) {
            if (!(list >> r & 1)) continue;
            if (r == 15) pcoff = off + 4 * k;
            else if (load && (u32)r == rn) rnoff = off + 4 * k;
            else e_mem(e, load, (u32)r, rn, off + 4 * k);
            k++;
        }
        if (load && (list >> rn & 1)) e_mem(e, true, rn, rn, rnoff);
        if (list & 0x8000) {
            if (!wb) { e_mem(e, true, 15, rn, pcoff); return; }
            /* rn moved to pc's word, then past it as pc is loaded: where rn ends */
            {
                const i32 end = up ? 4 * n : -4 * n, d = end - pcoff;
                if (d < -255 || d > 255) { e->bad = true; return; }
                e_addk(e, rn, rn, pcoff);
                if (d) e32(e, 0xF850F900u | rn << 16 | (u32)(d > 0) << 9 | (u32)(d < 0 ? -d : d));
                else e_mem(e, true, 15, rn, 0);
            }
            return;
        }
        if (wb) e_addk(e, rn, rn, up ? 4 * n : -4 * n);
    }
}

/* Registers named in the usual fields that must not be sp or pc. */
static bool plain(u32 r) { return r != 13 && r != 15; }

static void do_media(em *e, u32 w, u32 v)
{
    const u32 op1 = w >> 20 & 31, op2 = w >> 5 & 7, a = w >> 16 & 15, d = w >> 12 & 15, s = w >> 8 & 15, m = w & 15;
    if (op1 >= 0x18) {
        if (op1 == 0x18 && op2 == 0) { if (!plain(a) || !plain(s) || !plain(m) || d == 13) goto bad; e32(e, (0xFB70F000u & ~0xF000u) | m << 16 | (d == 15 ? 15u : d) << 12 | a << 8 | s); return; }
        if ((op1 & 0x1E) == 0x1A && (op2 & 3) == 2) { e32(e, 0xF3400000u | m << 16 | (w >> 9 & 7) << 12 | d << 8 | (w >> 7 & 3) << 6 | (w >> 16 & 31)); goto chk; }   /* sbfx */
        if ((op1 & 0x1E) == 0x1E && (op2 & 3) == 2) { e32(e, 0xF3C00000u | m << 16 | (w >> 9 & 7) << 12 | d << 8 | (w >> 7 & 3) << 6 | (w >> 16 & 31)); goto chk; }   /* ubfx */
        if ((op1 & 0x1E) == 0x1C && (op2 & 3) == 0) {                                                                                                                   /* bfi, bfc */
            /* Clang aligns the stack with bfc sp, #0, #n. Use the same
               scratch-register sequence as bic sp, sp, #(2^n - 1). */
            if (d == 13 && m == 15 && !(w >> 7 & 31) && (w >> 16 & 31) < 8) {
                do_dp(e, 0xE3CDD000u | ((2u << (w >> 16 & 31)) - 1), v);
                return;
            }
            if (!plain(d) || m == 13 || (w >> 16 & 31) < (w >> 7 & 31)) goto bad;
            e32(e, 0xF3600000u | m << 16 | (w >> 9 & 7) << 12 | d << 8 | (w >> 7 & 3) << 6 | (w >> 16 & 31));
            return;
        }
        if (op1 == 0x1F && op2 == 7) { e16(e, 0xDE00 | (m & 15)); e->falls = false; return; }                                                                            /* udf */
        goto bad;
    }
    if (op1 >= 0x10) {
        /* a = Rd, d = Ra, s = Rm, m = Rn */
        if (!plain(a) || !plain(s) || !plain(m) || d == 13) goto bad;
        if (op1 == 0x10 && op2 < 4) { e32(e, (op2 & 2 ? 0xFB400000u : 0xFB200000u) | m << 16 | d << 12 | a << 8 | (op2 & 1) << 4 | s); return; }     /* smlad, smlsd, smuad, smusd */
        if (op1 == 0x11 && op2 == 0 && d == 15) { e32(e, 0xFB90F0F0u | m << 16 | a << 8 | s); return; }                                              /* sdiv */
        if (op1 == 0x13 && op2 == 0 && d == 15) { e32(e, 0xFBB0F0F0u | m << 16 | a << 8 | s); return; }                                              /* udiv */
        if (op1 == 0x14 && op2 < 4 && d != 15 && a != d) { e32(e, (op2 & 2 ? 0xFBD000C0u : 0xFBC000C0u) | m << 16 | d << 12 | a << 8 | (op2 & 1) << 4 | s); return; }
        if (op1 == 0x15 && op2 < 2) { e32(e, 0xFB500000u | m << 16 | d << 12 | a << 8 | (op2 & 1) << 4 | s); return; }                               /* smmla, smmul */
        if (op1 == 0x15 && op2 >= 6 && d != 15) { e32(e, 0xFB600000u | m << 16 | d << 12 | a << 8 | (op2 & 1) << 4 | s); return; }                   /* smmls */
        goto bad;
    }
    if (op1 < 8) {
        /* parallel additions: s (1), q (2), sh (3), u (5), uq (6), uh (7) */
        static const u8 kind[8] = { 0xFF, 0, 1, 2, 0xFF, 4, 5, 6 };
        static const u8 what[8] = { 0x9, 0xA, 0xE, 0xD, 0x8, 0xFF, 0xFF, 0xC };       /* add16 asx sax sub16 add8 - - sub8 */
        const u32 k = kind[op1], q = what[op2];
        if (k == 0xFF || q == 0xFF || s != 15 || !plain(a) || !plain(d) || !plain(m)) goto bad;
        e32(e, 0xFA00F000u | q << 20 | a << 16 | d << 8 | k << 4 | m);
        return;
    }
    if (op1 == 8 && (op2 & 1) == 0) {                                                   /* pkhbt, pkhtb */
        if (!plain(a) || !plain(d) || !plain(m)) goto bad;
        e32(e, 0xEAC00000u | a << 16 | (w >> 9 & 7) << 12 | d << 8 | (w >> 7 & 3) << 6 | (w >> 6 & 1) << 5 | m);
        return;
    }
    if (op1 == 8 && op2 == 5 && s == 15) { if (!plain(a) || !plain(d) || !plain(m)) goto bad; e32(e, 0xFAA0F080u | a << 16 | d << 8 | m); return; }            /* sel */
    if (((op1 & 0x1E) == 0xA || (op1 & 0x1E) == 0xE) && !(op2 & 1)) {                   /* ssat, usat */
        if ((op2 & 2) && !(w >> 7 & 31)) goto bad;                                      /* asr #32: no such form */
        e32(e, (op1 & 4 ? 0xF3800000u : 0xF3000000u) | (w >> 6 & 1) << 21 | m << 16 | (w >> 9 & 7) << 12 | d << 8 | (w >> 7 & 3) << 6 | (w >> 16 & 31));
        goto chk;
    }
    if ((op1 == 0xA || op1 == 0xE) && op2 == 1 && s == 15) { e32(e, (op1 & 4 ? 0xF3A00000u : 0xF3200000u) | m << 16 | d << 8 | a); goto chk; }               /* ssat16, usat16 */
    if (op2 == 3 && !(w >> 8 & 3)) {                                                    /* extend, with an addition unless a is 15 */
        static const u8 which[8] = { 2, 0xFF, 4, 0, 3, 0xFF, 5, 1 };                    /* sxtb16 - sxtb sxth uxtb16 - uxtb uxth */
        const u32 q = which[op1 & 7];
        if (q == 0xFF || a == 13) goto bad;
        e32(e, 0xFA00F080u | q << 20 | a << 16 | d << 8 | (w >> 10 & 3) << 4 | m);
        goto chk;
    }
    if (a == 15 && s == 15) {
        u32 q = 0;
        if (op1 == 0xB && op2 == 1) q = 0xFA90F080u;        /* rev */
        else if (op1 == 0xB && op2 == 5) q = 0xFA90F090u;   /* rev16 */
        else if (op1 == 0xF && op2 == 1) q = 0xFA90F0A0u;   /* rbit */
        else if (op1 == 0xF && op2 == 5) q = 0xFA90F0B0u;   /* revsh */
        if (q) { e32(e, q | m << 16 | d << 8 | m); goto chk; }
    }
bad:
    e->bad = true;
    return;
chk:
    if (!plain(d) || !plain(m)) e->bad = true;
}

/* cond 000: multiplies, exclusives, halfword loads, and what hides among them. */
static void do_misc0(em *e, u32 w, u32 v)
{
    const u32 a = w >> 16 & 15, d = w >> 12 & 15, s = w >> 8 & 15, m = w & 15, op = w >> 20 & 31;
    if ((w & 0x0F0000F0u) == 0x00000090u) {
        /* multiplies: a = RdHi/Rd, d = RdLo/Ra, s = Rm, m = Rn */
        const u32 k = w >> 21 & 7, f = w >> 20 & 1;
        if (!plain(a) || !plain(s) || !plain(m) || (k && !plain(d)) || (!k && d)) goto bad;
        if (k >= 4 && a == d) goto bad;
        if (k == 0) e32(e, 0xFB00F000u | m << 16 | a << 8 | s);
        else if (k == 1) e32(e, 0xFB000000u | m << 16 | d << 12 | a << 8 | s);
        else if (k == 3 && !f) e32(e, 0xFB000010u | m << 16 | d << 12 | a << 8 | s);
        else if (k == 2 && !f) e32(e, 0xFBE00060u | m << 16 | d << 12 | a << 8 | s);
        else if (k >= 4 && !f) e32(e, (k == 4 ? 0xFBA00000u : k == 5 ? 0xFBE00000u : k == 6 ? 0xFB800000u : 0xFBC00000u) | m << 16 | d << 12 | a << 8 | s);
        else goto bad;
        if (f) e_dpr(e, T_ORR, 1, a, 15, a, 0, 0);          /* N and Z of the result; the rest as they were */
        return;
    }
    if ((w & 0x0F0000F0u) == 0x01000090u) {
        /* swp, ldrex and strex: a = Rn */
        const u32 k = w >> 20 & 15;
        if (a == 15) goto bad;
        if (k == 0 || k == 4) {
            scr sc = { 0, 0 };
            u32 x, y;
            int top;
            if (s || !plain(d) || !plain(m) || a == d || a == m || a == 13) goto bad;
            x = pick(1u << a | 1u << d | 1u << m, &sc.mask);
            y = pick(1u << a | 1u << d | 1u << m, &sc.mask);
            if (x > 7 || y > 7) goto bad;
            e_push(e, &sc);
            top = e->n;
            if (k == 0) { e32(e, 0xE8500F00u | a << 16 | x << 12); e32(e, 0xE8400000u | a << 16 | m << 12 | y << 8); }
            else { e32(e, 0xE8D00F4Fu | a << 16 | x << 12); e32(e, 0xE8C00F40u | a << 16 | m << 12 | y); }
            e16(e, 0xB100 | 1u << 3 | y);                    /* cbz y, over the next */
            e->h[e->n - 1] = (u16)(0xB100 | y);              /* (cbz: to pc + 4 + 0) */
            e16(e, 0xE000 | (((u32)(top - e->n - 2)) & 0x7FF));
            e_mov(e, d, x);
            e_pop(e, &sc);
            return;
        }
        if ((w & 0xF00) != 0xF00 || !plain(d) || k < 8) goto bad;
        if (k & 1) {                                          /* loads: d = Rt */
            if (m != 15) goto bad;
            if (k == 9) e32(e, 0xE8500F00u | a << 16 | d << 12);
            else if (k == 11) { if ((d & 1) || d >= 12) goto bad; e32(e, 0xE8D0007Fu | a << 16 | d << 12 | (d + 1) << 8); }
            else e32(e, (k == 13 ? 0xE8D00F4Fu : 0xE8D00F5Fu) | a << 16 | d << 12);
        } else {                                              /* stores: d = Rd, m = Rt */
            if (!plain(m) || d == a || d == m) goto bad;
            if (k == 8) e32(e, 0xE8400000u | a << 16 | m << 12 | d << 8);
            else if (k == 10) { if ((m & 1) || m >= 12 || d == m + 1) goto bad; e32(e, 0xE8C00070u | a << 16 | m << 12 | (m + 1) << 8 | d); }
            else e32(e, (k == 12 ? 0xE8C00F40u : 0xE8C00F50u) | a << 16 | m << 12 | d);
        }
        return;
    }
    if ((w & 0x90u) == 0x90u && (w & 0x60u)) {
        /* halfwords, signed bytes, pairs */
        mem x;
        const u32 k = w >> 5 & 3;
        const bool l = w >> 20 & 1, reg = !(w >> 22 & 1);
        x.pair = !l && k >= 2;
        x.load = l || k == 2;
        x.op = k == 1 ? (l ? 0xF830 : 0xF820) : k == 2 ? 0xF910 : 0xF930;
        if (reg && s) goto bad;
        if (!(w >> 24 & 1) && (w >> 21 & 1)) goto bad;
        do_mem(e, &x, w, v, reg, reg ? 0 : s << 4 | m, 0, 0);
        return;
    }
    if ((op & 0x19) == 0x10) {
        const u32 k = w >> 4 & 15, q = op >> 1 & 3;
        if (k == 0 && !(w & 0xF00)) {
            if (q == 0 && a == 15 && plain(d) && !m) { e32(e, 0xF3EF8000u | d << 8); return; }                    /* mrs, cpsr */
            if (q == 1 && d == 15 && plain(m) && !(a & 3) && a) { e32(e, 0xF3808000u | m << 16 | a << 8); return; }    /* msr cpsr_f/s */
            goto bad;
        }
        if (q == 1 && (w & 0xFFF00u) == 0xFFF00u && k == 1) { if (m == 15) goto bad; e16(e, 0x4700 | m << 3); e->falls = false; return; }  /* bx */
        if (q == 1 && (w & 0xFFF00u) == 0xFFF00u && k == 3) {                                                    /* blx: the return address is the original's */
            if (m == 15 || m == 13) goto bad;
            if (m == 14) {
                scr sc = { 0, 0 };
                u32 lo_ = pick(1u << 14, &sc.mask), hi_ = pick(1u << 14, &sc.mask);
                e_push(e, &sc);
                e_mem(e, true, hi_, 13, 4);
                e_mem(e, false, 14, 13, 4);
                e_lea(e, 14, moved(e, v + 4) | 1);
                e32(e, 0xE8BD8000u | 1u << lo_);
            } else {
                e_lea(e, 14, moved(e, v + 4) | 1);
                e16(e, 0x4700 | m << 3);
            }
            e->falls = false;
            return;
        }
        if (q == 3 && k == 1 && a == 15 && s == 15) { if (!plain(d) || !plain(m)) goto bad; e32(e, 0xFAB0F080u | m << 16 | d << 8 | m); return; }     /* clz */
        if (k == 5 && !s) { if (!plain(a) || !plain(d) || !plain(m)) goto bad; e32(e, 0xFA80F080u | a << 16 | d << 8 | ((q & 1) << 1 | q >> 1) << 4 | m); return; }   /* qadd... */
        if (q == 1 && k == 7) { e16(e, 0xBE00 | m); return; }                                                    /* bkpt */
        if (k >= 8 && !(k & 1)) {
            /* halfword multiplies: a = Rd/RdHi, d = Ra/RdLo, s = Rm, m = Rn */
            const u32 nx = k >> 1 & 1, my = k >> 2 & 1;
            if (!plain(a) || !plain(s) || !plain(m)) goto bad;
            if (q == 0) { if (!plain(d)) goto bad; e32(e, 0xFB100000u | m << 16 | d << 12 | a << 8 | nx << 5 | my << 4 | s); return; }
            if (q == 1 && !nx) { if (!plain(d)) goto bad; e32(e, 0xFB300000u | m << 16 | d << 12 | a << 8 | my << 4 | s); return; }
            if (q == 1) { if (d) goto bad; e32(e, 0xFB30F000u | m << 16 | a << 8 | my << 4 | s); return; }
            if (q == 2) { if (!plain(d) || a == d) goto bad; e32(e, 0xFBC00080u | m << 16 | d << 12 | a << 8 | nx << 5 | my << 4 | s); return; }
            if (d) goto bad;
            e32(e, 0xFB10F000u | m << 16 | a << 8 | nx << 5 | my << 4 | s);
            return;
        }
        goto bad;
    }
    do_dp(e, w, v);
    return;
bad:
    e->bad = true;
}

static void do_coproc(em *e, u32 w, u32 v)
{
    const u32 cp = w >> 8 & 15, rn = w >> 16 & 15;
    w = (w & 0x0FFFFFFFu) | 0xE0000000u;                  /* (a condition is the branch around it) */
    if (cp == 10 || cp == 11) {
        if ((w & 0x0E000000u) == 0x0C000000u) {              /* loads and stores */
            const bool p = w >> 24 & 1, up = w >> 23 & 1, wb = w >> 21 & 1;
            if ((w & 0x0FE00000u) == 0x0C400000u) {          /* two registers */
                if (rn == 13 || rn == 15 || (w >> 12 & 15) == 13 || (w >> 12 & 15) == 15 || (w & 0xD0) != 0x10) { e->bad = true; return; }
                e32(e, w);
                return;
            }
            if (!(p || up || wb)) { e->bad = true; return; }
            if (p && !wb && rn == 15) {
                const u32 to = v + 8 + (up ? (w & 255) * 4 : 0u - (w & 255) * 4);
                const i32 d = (i32)(to - ((here(e) + 4) & ~3u));
                if (!(w >> 20 & 1)) { e->bad = true; return; }
                if (d >= -1020 && d <= 1020) e32(e, (w & 0xFF7FFF00u) | (u32)(d >= 0) << 23 | (u32)(d < 0 ? -d : d) >> 2);
                else {
                    scr sc = { 0, 0 };
                    const u32 a = pick(0, &sc.mask);
                    e_push(e, &sc);
                    e_lea(e, a, to);
                    e32(e, (w & 0xFFF0FF00u) | a << 16 | 1u << 23);
                    e_pop(e, &sc);
                }
                return;
            }
            if (rn == 15 || !((p && !wb) || p != up) || (!(p && !wb) && !(w & 255))) { e->bad = true; return; }
            e32(e, w);
            return;
        }
        if ((w & 0x0F000010u) == 0x0E000010u) {              /* between a register and the VFP's: vmrs to the flags has 15 there */
            const u32 rt = w >> 12 & 15;
            if (rt == 13 || (rt == 15 && (w & 0x0FFF0FFFu) != 0x0EF10A10u)) { e->bad = true; return; }
        } else if ((w & 0x0F000000u) != 0x0E000000u) { e->bad = true; return; }
        e32(e, w);
        return;
    }
    if (cp == 15 && (w & 0x0F000010u) == 0x0E000010u && (w >> 12 & 15) != 13) {
        const u32 rt = w >> 12 & 15;
        if ((w & 0x0FFF0FFFu) == 0x0E1D0F70u) {              /* the thread pointer */
            u8 b[24];
            u32 n, i;
            if (rt == 15 || !e->t->tp || !(n = e->t->tp(b, (int)rt))) { e->bad = true; return; }
            for (i = 0; i < n; i += 2) e16(e, mg_rd16(b + i));
            return;
        }
        /* the barriers of ARMv6 */
        if ((w & 0x0FFF0FFFu) == 0x0E070FBAu) { e32(e, 0xF3BF8F5Fu); return; }
        if ((w & 0x0FFF0FFFu) == 0x0E070F9Au) { e32(e, 0xF3BF8F4Fu); return; }
        if ((w & 0x0FFF0FFFu) == 0x0E070F95u) { e32(e, 0xF3BF8F6Fu); return; }
    }
    e->bad = true;
}

static void do_uncond(em *e, u32 w, u32 v)
{
    const u32 rn = w >> 16 & 15;
    if ((w & 0xFE000000u) == 0xFA000000u) return;             /* (blx: seen to before) */
    if ((w & 0xFE000000u) == 0xF2000000u) { e32(e, 0xEF000000u | (w >> 24 & 1) << 28 | (w & 0x00FFFFFFu)); return; }    /* Advanced SIMD */
    if ((w & 0xFF100000u) == 0xF4000000u) { if (rn == 15 || (w & 15) == 15 ? rn == 15 : 0) { e->bad = true; return; } e32(e, 0xF9000000u | (w & 0x00FFFFFFu)); return; }
    if ((w & 0xFD70F000u) == 0xF550F000u || (w & 0xFD70F000u) == 0xF510F000u || (w & 0xFD70F000u) == 0xF450F000u) {     /* pld, pldw, pli: a hint */
        if (!(w >> 25 & 1) && rn != 15 && (w >> 23 & 1)) e32(e, ((w >> 24 & 1) ? 0xF890F000u : 0xF990F000u) | rn << 16 | (w & 0xFFF));
        else e32(e, 0xF3AF8000u);
        return;
    }
    if (w == 0xF57FF01Fu) { e32(e, 0xF3BF8F2Fu); return; }
    if ((w & 0xFFFFFFC0u) == 0xF57FF040u && (w >> 4 & 3) < 3) { e32(e, 0xF3BF8F00u | (w & 0xFF)); return; }
    if ((w & 0xFF000E10u) == 0xFE000A00u) { e32(e, w); return; }    /* ARMv8's VFP */
    (void)v;
    e->bad = true;
}

/* A 16-bit form that does the same under `it`, or 0. */
static u32 narrow(u32 w)
{
    const u32 op = w >> 21 & 15, s = w >> 20 & 1, rn = w >> 16 & 15, rd = w >> 12 & 15, rm = w & 15;
    w &= 0x0FFFFFFFu;
    if ((w & 0x0FFFFFF0u) == 0x012FFF10u && rm != 15) return 0x4700 | rm << 3;
    if ((w & 0x0FF00000u) == 0x03A00000u && rd < 8 && a_imm(w) < 256) return 0x2000 | rd << 8 | a_imm(w);
    if ((w & 0x0FF00000u) == 0x03500000u && rn < 8 && a_imm(w) < 256) return 0x2800 | rn << 8 | a_imm(w);
    if ((w & 0x0FFF0FF0u) == 0x01A00000u && rd < 13 && rm < 13) return 0x4600 | (rd & 8) << 4 | rm << 3 | (rd & 7);
    if ((w & 0x0FF0FFF0u) == 0x01500000u && rn < 8 && rm < 8) return 0x4280 | rm << 3 | rn;
    if ((w & 0x0E000000u) == 0x02000000u && !s && (op == 4 || op == 2) && rd < 8 && rn < 8) {
        const u32 x = a_imm(w), sub = op == 2;
        if (x < 8) return 0x1C00 | sub << 9 | x << 6 | rn << 3 | rd;
        if (rd == rn && x < 256) return 0x3000 | sub << 11 | rd << 8 | x;
    }
    if ((w & 0x0E000FF0u) == 0 && !s && (op == 4 || op == 2) && rd < 8 && rn < 8 && rm < 8) return 0x1800 | (u32)(op == 2) << 9 | rm << 6 | rn << 3 | rd;
    if ((w & 0x0F200000u) == 0x05000000u && (w >> 23 & 1) && rd < 8 && rn < 8) {
        const u32 x = w & 0xFFF, l = w >> 20 & 1;
        if (w >> 22 & 1) { if (x < 32) return 0x7000 | l << 11 | x << 6 | rn << 3 | rd; }
        else if (x < 128 && !(x & 3)) return 0x6000 | l << 11 | (x >> 2) << 6 | rn << 3 | rd;
    }
    if ((w & 0x0FFF0000u) == 0x08BD0000u && (w & 0xFFFF) && !(w & 0x7F00)) return 0xBC00 | (w >> 15 & 1) << 8 | (w & 0xFF);
    return 0;
}

/*
 * The instruction `w` of address v, written for where e is; `placed`: in its own place, where a call's return address
 * comes right by itself. A condition is a branch around it.
 */
static void one(em *e, u32 w, u32 v, bool placed)
{
    const u32 cond = w >> 28;
    int skip = -1;
    u32 b;
    e->falls = true;
    if (cond != 15 && (w & 0x0F000000u) == 0x0A000000u) {                     /* b */
        const u32 to = v + 8 + (u32)((i32)(w << 8) >> 6);
        const u8 f = flag_at(e, to);
        if (cond == 14) { e->falls = false; e_goto(e, to); return; }
        if ((f & F_INSN) && !(f & F_ENTRY) && moved(e, to) == to && enc_bcc(cond, here(e), to, &b)) { e32(e, b); return; }
        skip = e->n;
        e16(e, 0);
        e_goto(e, to);
        goto end;
    }
    if (cond != 15 && cond != 14) {
        const u32 h = placed ? narrow(w) : 0;
        if (h) { e16(e, 0xBF08 | cond << 4); e16(e, h); return; }
        skip = e->n;
        e16(e, 0);
    }
    if ((cond != 15 && (w & 0x0F000000u) == 0x0B000000u) || (w & 0xFE000000u) == 0xFA000000u) {     /* bl, blx */
        u32 to = v + 8 + (u32)((i32)(w << 8) >> 6);
        const bool t_ = cond == 15;
        if (t_) to |= w >> 23 & 2;
        if (placed && cond >= 14 && moved(e, v + 4) == v + 4 && (!t_ || moved(e, to) == to)) {
            if (enc_b(here(e), to, true, &b)) {
                if (!t_) b &= ~0x1000u;                       /* blx, to the ARM instruction a function begins with */
                e32(e, b);
                return;
            }
        }
        e_lea(e, 14, moved(e, v + 4) | 1);
        if (t_) e_jump(e, moved(e, to));
        else if (moved(e, to) != to) e_jump(e, moved(e, to));
        else e_jump_abs(e, e->t->load + to);
        e->falls = false;
        goto end;
    }
    if (cond == 15) { do_uncond(e, w, v); return; }
    if (placed && cond == 14 && (w & 0x0FFFFFF0u) == 0x012FFF30u && (w & 15) < 13 && moved(e, v + 4) == v + 4) { e16(e, 0xBF00); e16(e, 0x4780 | (w & 15) << 3); return; }
    switch (w >> 25 & 7) {
    case 0: do_misc0(e, w, v); break;
    case 1:
        if ((w & 0x0F900000u) == 0x03000000u && !((w >> 20) & 1)) {                          /* movw, movt, hints */
            const u32 x = (w >> 4 & 0xF000) | (w & 0xFFF), rd = w >> 12 & 15, k = w >> 20 & 15;
            if (k == 0 || k == 4) {
                if (!plain(rd)) { e->bad = true; break; }
                if (k) e_movt(e, rd, x); else e_movw(e, rd, x);
            } else if ((w & 0x0FFFFF00u) == 0x0320F000u && (w & 255) < 6) e32(e, 0xF3AF8000u | (w & 7));
            else if ((w & 0x0FF3F000u) == 0x0320F000u && (w >> 16 & 15)) {                   /* msr cpsr_f, #x */
                scr sc = { 0, 0 };
                const u32 a = pick(0, &sc.mask);
                e_push(e, &sc);
                e_const(e, a, a_imm(w));
                e32(e, 0xF3808000u | a << 16 | (w >> 16 & 15) << 8);
                e_pop(e, &sc);
            } else e->bad = true;
            break;
        }
        do_dp(e, w, v);
        break;
    case 3:
        if (w >> 4 & 1) { do_media(e, w, v); break; }
        /* fall through */
    case 2: {
        mem x;
        x.pair = false;
        x.load = w >> 20 & 1;
        x.op = (w >> 22 & 1 ? 0xF800 : 0xF840) | (x.load ? 0x10 : 0);
        do_mem(e, &x, w, v, w >> 25 & 1, w & 0xFFF, w >> 5 & 3, w >> 7 & 31);
        break;
    }
    case 4: do_ldm(e, w); break;
    case 5: break;
    case 6: do_coproc(e, w, v); break;
    case 7:
        if (w >> 24 & 1) {
            if (w & 0xFFFFFF) { e->bad = true; break; }
            if (e->nsvc == 2) { e->bad = true; break; }
            if (e->t->svc_entry) {
                /* Same contract as lead_out_svc. The no-stack fallback
                   returns to LR+4, where the registered Thumb trap lives. */
                e32(e, 0xE92D5000u);                  /* push.w {ip, lr} */
                e_const(e, 12, e->t->svc_entry);
                e16(e, 0x47E0);                       /* blx ip */
                e16(e, 0xE001);                       /* b pop */
                e16(e, 0xBF00);
            }
            e->svc_at[e->nsvc++] = e->n;
            e16(e, 0xDF00);
            if (e->t->svc_entry) e32(e, 0xE8BD5000u); /* pop.w {ip, lr} */
            else if (placed) e16(e, 0xBF00);
        } else do_coproc(e, w, v);
        break;
    }
end:
    if (skip >= 0 && !e->bad) {
        const int d = e->n - skip - 2;
        if (d > 127) e->bad = true;
        else e->h[skip] = (u16)(0xD000 | (cond ^ 1) << 8 | (d & 255));
        e->falls = true;
        if (d < 0) e->bad = true;
    }
}

static void em_start(em *e, mg_a2t *t, const u8 *flags, u32 at)
{
    memset(e, 0, sizeof(*e));
    e->t = t;
    e->at = at;
    e->flags = flags;
}
static void em_write(mg_a2t *t, const em *e, u32 at)
{
    int i;
    for (i = 0; i < e->n; i++) mg_wr16(t->base + (i32)(at + (u32)i * 2), e->h[i]);
    for (i = 0; i < e->nabs; i++) t->absolute(t->ctx, at + (u32)e->abs_at[i] * 2);
    for (i = 0; i < e->nsvc; i++) t->svc(t->ctx, at + (u32)e->svc_at[i] * 2);
}

u32 mg_a2t_one(mg_a2t *t, u32 w, u32 v, u32 at, u8 *out)
{
    em e;
    int i;
    em_start(&e, t, NULL, at);
    one(&e, w, v, false);
    if (e.bad) return 0;
    if (e.falls) e_jump(&e, v + 4);
    for (i = 0; i < e.n; i++) mg_wr16(out + i * 2, e.h[i]);
    return (u32)e.n * 2;
}

/* ---------------------------------------------------------------- finding the code */

typedef struct finder {
    mg_a2t *t;
    u8 *fl;                   /* per word of [lo, hi) */
    u32 *work, nwork, cwork;  /* pairs: address, the call it was come to past (1: none) */
    u32 *seen, nseen, cseen;  /* words marked for this function */
    u32 *roots, nroots, croots;
    u32 why;                  /* the word it was refused for */
} finder;

static bool push(u32 **a, u32 *n, u32 *cap, u32 x)
{
    if (*n == *cap) {
        u32 c = *cap ? *cap * 2 : 256;
        u32 *g = (u32 *)realloc(*a, c * sizeof(u32));
        if (!g) return false;
        *a = g;
        *cap = c;
    }
    (*a)[(*n)++] = x;
    return true;
}
static bool has(const u32 *a, u32 n, u32 x)
{
    u32 lo = 0, hi = n;
    while (lo < hi) {
        const u32 mid = lo + (hi - lo) / 2;
        if (a[mid] == x) return true;
        if (a[mid] < x) lo = mid + 1; else hi = mid;
    }
    return false;
}
static bool in_sections(const mg_a2t *t, u32 v)
{
    int i;
    if ((v & 3) || v < t->lo || v + 4 > t->hi) return false;
    if (!t->ncode) return true;
    for (i = 0; i < t->ncode; i++)
        if (v >= t->code[i][0] && v + 4 <= t->code[i][1]) return true;
    return false;
}
static u8 *fl(finder *f, u32 v) { return &f->fl[(v - f->t->lo) >> 2]; }

static bool mark(finder *f, u32 v, u8 bits)
{
    u8 *p = fl(f, v);
    if (!(*p & (F_INSN | F_DATA | F_TARGET | F_TABLE)) && !push(&f->seen, &f->nseen, &f->cseen, v)) return false;
    *p |= bits;
    return true;
}
static void go(finder *f, u32 v, u32 past)
{
    push(&f->work, &f->nwork, &f->cwork, v);
    push(&f->work, &f->nwork, &f->cwork, past);
}

/* cmp rm, #n (n a table's last entry) in the few instructions before v. */
static i32 bound(const mg_a2t *t, u32 v, u32 rm)
{
    int k;
    for (k = 1; k <= 16 && v >= t->lo + 4u * (u32)k; k++) {
        const u32 w = rd32(t, v - 4u * (u32)k);
        if ((w & 0x0FF00000u) == 0x03500000u && (w >> 16 & 15) == rm) return (i32)a_imm(w);
    }
    return -1;
}

/*
 * A jump worked out from a register: its table's targets. add pc, pc, rm, lsl #n: into the instructions after it; add pc,
 * rn, rm: offsets in a table, each from the table, whose address one of the two is.
 */
static bool table(finder *f, u32 v, u32 w)
{
    mg_a2t *t = f->t;
    const u32 rn = w >> 16 & 15, rm = w & 15, sh = w >> 7 & 31;
    i32 n, i;
    if ((w & 0x0FF0F060u) == 0x0080F000u && !(w >> 4 & 1) && rn == 15 && rm < 13 && sh >= 2 && sh < 7) {
        n = bound(t, v, rm);
        if (n < 0 || n > 4096) return false;
        for (i = 0; i <= n; i++) {
            const u32 to = v + 8 + ((u32)i << sh);
            if (!in_sections(t, to)) return false;
            go(f, to, 1);
        }
        return mark(f, v, F_TABLE);
    }
    if ((w & 0x0FF0FFF0u) == 0x0080F000u && rn < 13 && rm < 13) {
        u32 tab = 0, reg = 0, most;
        int k;
        for (k = 1; k <= 12 && !tab && v >= t->lo + 4u * (u32)k; k++) {
            const u32 at = v - 4u * (u32)k, q = rd32(t, at), rd = q >> 12 & 15;
            if (((q & 0x0FFF0000u) == 0x028F0000u || (q & 0x0FFF0000u) == 0x024F0000u) && (rd == rn || rd == rm)) {
                tab = at + 8 + ((q >> 23 & 1) ? a_imm(q) : 0u - a_imm(q));
                reg = rd;
            }
        }
        if (!tab || !in_sections(t, tab)) return false;
        (void)reg;
        for (n = -1, k = 1; k <= 24 && n < 0 && v >= t->lo + 4u * (u32)k; k++) {
            const u32 q = rd32(t, v - 4u * (u32)k);
            if ((q & 0x0FF00000u) == 0x03500000u) n = (i32)a_imm(q);
        }
        if (n < 0 || n > 4096) return false;
        most = tab + 4u * (u32)(n + 1);
        for (i = 0; i <= n; i++) {
            const u32 e = tab + 4u * (u32)i;
            u32 to;
            if (e + 4 > most || !in_sections(t, e)) return false;
            to = tab + rd32(t, e);
            if ((to & 3) || !in_sections(t, to)) return false;
            if (!mark(f, e, F_DATA)) return false;
            go(f, to, 1);
        }
        return mark(f, v, F_TABLE);
    }
    return false;
}

/* ldr ip, [pc, #k] and, right after it, add pc, ip, pc (or pc, ip): a linker's jump. Where to (bit 0: Thumb). */
static bool far_jump(const mg_a2t *t, u32 v, u32 w, u32 *to)
{
    u32 r, q, lit;
    if ((w & 0x0FF0FFF0u) == 0x0080F000u && ((w & 15) == 15) != ((w >> 16 & 15) == 15) && v >= t->lo + 4) {
        r = (w & 15) == 15 ? w >> 16 & 15 : w & 15;
        q = rd32(t, v - 4);
        if ((q & 0x0F7F0000u) != 0x051F0000u || (q >> 12 & 15) != r) return false;
        lit = v + 4 + ((q >> 23 & 1) ? (q & 0xFFF) : 0u - (q & 0xFFF));
        if ((lit & 3) || lit < t->lo || lit + 4 > t->hi) return false;
        *to = v + 8 + rd32(t, lit);
        return true;
    }
    return false;
}

static void root(finder *f, u32 v)
{
    if (!in_sections(f->t, v) || (*fl(f, v) & (F_ENTRY | F_BAD | F_QUEUED)) || is_plt(f->t, v)) return;
    if (has(f->t->thumb, f->t->nthumb, v)) return;
    if (push(&f->roots, &f->nroots, &f->croots, v)) *fl(f, v) |= F_QUEUED;
}

static void forget(finder *f)
{
    u32 i;
    for (i = 0; i < f->nseen; i++) *fl(f, f->seen[i]) &= (u8)~(F_INSN | F_DATA | F_TARGET | F_TABLE);
    f->nseen = f->nwork = 0;
}

/* Everything the function at `at` runs, marked. 0: refused; 1: found; 2: to be done again, a call in it found not to return. */
static int follow(finder *f, u32 at, u32 *callees, u32 *ncallees, u32 cap)
{
    mg_a2t *t = f->t;
    *ncallees = 0;
    go(f, at, 1);
    while (f->nwork) {
        u32 past = f->work[--f->nwork], v = f->work[--f->nwork];
        bool first = true;
        for (;;) {
            u32 w, to = 0, cond;
            em e;
            u8 *p;
            if (!in_sections(t, v)) goto stuck;
            p = fl(f, v);
            if (*p & F_INSN) { if (first) *p |= F_TARGET; break; }
            if (*p & F_DATA) goto stuck;
            if (v != at && (has(t->thumb, t->nthumb, v) || is_plt(t, v))) goto stuck;
            /* Run past a call into another function: the call does not return. */
            if (!first && past != 1 && v != at && has(t->starts, t->nstarts, v)) break;
            w = rd32(t, v);
            cond = w >> 28;
            f->why = v;
            em_start(&e, t, NULL, v);
            one(&e, w, v, false);
            if (far_jump(t, v, w, &to)) { e.bad = false; e.falls = false; if (!(to & 1)) { if (*ncallees < cap) callees[(*ncallees)++] = to; } to = 0; }
            else if (!e.bad && (w & 0x0FF0F000u) == 0x0080F000u && cond != 15 && !(w >> 25 & 1)) {
                if (!mark(f, v, F_INSN) || !table(f, v, w)) goto stuck;
            }
            else if (!e.bad && (w & 0x0E5F0000u) == 0x061F0000u && (w >> 12 & 15) == 15 && cond != 15) e.bad = true;   /* a table of addresses */
            if (e.bad) goto stuck;
            if (!mark(f, v, F_INSN | (first ? F_TARGET : 0))) return 0;
            first = false;
            /* literals */
            if (cond != 15 && ((w & 0x0E1F0000u) == 0x041F0000u || (w & 0x0E5F0090u) == 0x005F0090u || (w & 0x0F3F0E00u) == 0x0D1F0A00u)) {
                const u32 kind = w >> 25 & 7;
                u32 x = kind == 2 ? (w & 0xFFF) : kind == 0 ? (w >> 4 & 0xF0) | (w & 15) : (w & 255) * 4, lit, k, words = 1;
                if (kind == 6 && (w & 0xF00) == 0xB00) words = 2;
                lit = (w >> 23 & 1) ? v + 8 + x : v + 8 - x;
                for (k = 0; k < words; k++) {
                    const u32 l = (lit & ~3u) + 4 * k;
                    if (l < t->lo || l + 4 > t->hi) continue;
                    if (*fl(f, l) & F_INSN) { f->why = l; goto stuck; }
                    if (!mark(f, l, F_DATA)) return 0;
                }
            }
            if (cond != 15 && (w & 0x0E000000u) == 0x0A000000u) {
                to = v + 8 + (u32)((i32)(w << 8) >> 6);
                if (w >> 24 & 1) {
                    if (*ncallees < cap) callees[(*ncallees)++] = to;
                    /* (What follows a call that does not return is not code.) */
                    if (cond == 14) { if (*fl(f, v) & F_NORETURN) break; past = v; }
                } else if (to != at && (has(t->starts, t->nstarts, to) || !in_sections(t, to) || is_plt(t, to))) {
                    if (*ncallees < cap) callees[(*ncallees)++] = to;                   /* a call in the last place */
                } else go(f, to, past);
                if (!(w >> 24 & 1) && cond == 14) {
                    /* mov lr, pc followed by B also returns at v+4. The generated
                       LR has its Thumb bit set, so the continuation must be translated. */
                    if (v >= t->lo + 4 && rd32(t, v - 4) == 0xE1A0E00Fu && (*fl(f, v - 4) & F_INSN))
                        go(f, v + 4, 1);
                    break;
                }
            } else if ((w & 0xFE000000u) == 0xFA000000u || (cond == 14 && (w & 0x0FFFFFF0u) == 0x012FFF30u)) {
                if (*fl(f, v) & F_NORETURN) break;
                past = v;
            } else if (!e.falls) {
                /* mov lr, pc before it: a call */
                if (v >= t->lo + 4 && rd32(t, v - 4) == 0xE1A0E00Fu && (*fl(f, v - 4) & F_INSN)) {
                    if (*fl(f, v) & F_NORETURN) break;
                    past = v;
                    first = true;
                } else break;
            }
            v += 4;
        }
        continue;
    stuck:
        if (past == 1) return 0;
        *fl(f, past) |= F_NORETURN;
        return 2;
    }
    return 1;
}

/* Whether what was found looks like code of ARM's: most of it unconditional. Asked of functions known only by a call's look. */
static bool likely(const finder *f, u32 v)
{
    u32 i, n = 0, al = 0;
    if (rd32(f->t, v) >> 28 < 14) return false;
    for (i = 0; i < f->nseen; i++) {
        const u8 x = f->fl[(f->seen[i] - f->t->lo) >> 2];
        if (!(x & F_INSN)) continue;
        n++;
        al += rd32(f->t, f->seen[i]) >> 28 >= 14;
    }
    return n >= 2 && al * 10 >= n * 6;
}

/* ---------------------------------------------------------------- the whole */

/* A `blx` of Thumb code at v to an ARM address, or 0. */
static u32 blx_target(const mg_a2t *t, u32 v)
{
    const u32 h = mg_rd16(t->base + v), l = mg_rd16(t->base + v + 2);
    u32 s, i1, i2, off;
    if ((h & 0xF800) != 0xF000 || (l & 0xD001) != 0xC000) return 0;
    s = h >> 10 & 1;
    i1 = ((l >> 13 & 1) ^ s) ^ 1;
    i2 = ((l >> 11 & 1) ^ s) ^ 1;
    off = i1 << 23 | i2 << 22 | (h & 0x3FF) << 12 | (l & 0x7FF) << 1;
    return ((v + 4) & ~3u) + off - (s << 24);
}

/*
 * The piece for the instruction at v, or for a function's first two (ent): emitted at `at`, going on wherever the next
 * instruction now is. `second`: where in it the second one's code begins.
 */
static bool build(em *e, mg_a2t *t, const u8 *flags, const entry *ent, u32 nent, u32 v, bool first_two, u32 at, u32 *second)
{
    bool two;
    em_start(e, t, flags, at);
    e->ent = ent;
    e->nent = nent;
    one(e, rd32(t, v), v, false);
    two = first_two && v + 8 <= t->hi && (flags[(v + 4 - t->lo) >> 2] & F_INSN);
    if (e->bad) return false;
    if (!two) {
        if (second) *second = 0;
        if (e->falls) e_goto(e, v + 4);
    } else {
        if (second) *second = (u32)e->n * 2;
        one(e, rd32(t, v + 4), v + 4, false);
        if (e->falls) e_goto(e, v + 8);
    }
    return !e->bad;
}

/* Room for that piece. Its length does not depend on where the others are, so it is written once all are placed. */
static bool place(mg_a2t *t, const u8 *flags, const entry *ent, u32 nent, u32 v, bool first_two, u32 *where, u32 *second)
{
    em e;
    u32 at = v, size = 0;
    int tries;
    for (tries = 0; tries < 4; tries++) {
        if (!build(&e, t, flags, ent, nent, v, first_two, at, second)) return false;
        if (size && (u32)e.n * 2 <= size) {
            *where = at;
            return true;
        }
        size = (u32)e.n * 2 + (tries ? 8 : 0) + 8;
        if (!t->island(t->ctx, v, size, first_two ? 0 : (1u << 24) - 256, &at)) return false;
    }
    return false;
}

static int by_entry(const void *a, const void *b)
{
    const entry *x = (const entry *)a, *y = (const entry *)b;
    return x->at < y->at ? -1 : x->at > y->at;
}

static void rewrite(finder *f)
{
    mg_a2t *t = f->t;
    u32 v, n = 0, i, k;
    entry *ent;
    for (i = 0; i < f->nroots; i++) n += (*fl(f, f->roots[i]) & F_ENTRY) != 0;
    if (!n || !(ent = (entry *)calloc(n, sizeof(*ent)))) return;
    for (i = 0, n = 0; i < f->nroots; i++)
        if (*fl(f, f->roots[i]) & F_ENTRY) ent[n++].at = f->roots[i];
    qsort(ent, n, sizeof(*ent), by_entry);
    /* (Two jumps cannot overlap: a function entered one instruction into another is that one's, by its piece.) */
    for (i = 0, k = 0; i < n; i++) {
        if (k && ent[i].at - ent[k - 1].at < 8) { *fl(f, ent[i].at) &= (u8)~F_ENTRY; t->stats.failed++; continue; }
        ent[k++] = ent[i];
    }
    n = k;
    /* The entries' pieces first placed, then written, from the original words. */
    for (i = 0; i < n; i++)
        if (!place(t, f->fl, ent, n, ent[i].at, true, &ent[i].piece, &ent[i].second)) { ent[i].piece = ent[i].at; ent[i].second = 0; }
    for (i = 0; i < n; i++) {
        em e;
        u32 second;
        if (ent[i].piece != ent[i].at && build(&e, t, f->fl, ent, n, ent[i].at, true, ent[i].piece, &second)) em_write(t, &e, ent[i].piece);
    }
    for (v = t->lo; v + 4 <= t->hi; v += 4) {
        const u8 x = *fl(f, v);
        em e;
        u32 at, b, to, w, second;
        bool far, into;
        if (!(x & F_INSN) || (x & F_ENTRY) || (v >= t->lo + 4 && (*fl(f, v - 4) & F_ENTRY))) continue;
        t->stats.instructions++;
        w = rd32(t, v);
        /* (What runs on into a function's jump is led to its piece instead.) */
        into = v + 8 <= t->hi && (*fl(f, v + 4) & F_ENTRY);
        far = far_jump(t, v, w, &to);
        em_start(&e, t, f->fl, v);
        e.ent = ent;
        e.nent = n;
        if (far) {
            /* (The constant's sum, done here.) */
            if (to & 1) e_jump(&e, to & ~1u); else e_goto(&e, to);
        } else one(&e, w, v, true);
        if (!e.bad && e.n == 1) e16(&e, 0xBF00);
        if (!e.bad && e.n == 2 && !e.nabs && !(into && e.falls)) { em_write(t, &e, v); continue; }
        t->stats.pieces++;
        if (far) {
            if (t->island(t->ctx, v, 16, (1u << 24) - 256, &at) && enc_b(v, at, false, &b)) {
                em_start(&e, t, f->fl, at);
                e.ent = ent;
                e.nent = n;
                if (to & 1) e_jump_abs(&e, t->load + to); else e_goto(&e, to);
                em_write(t, &e, at);
                goto lead;
            }
        } else if (place(t, f->fl, ent, n, v, false, &at, &second) && build(&e, t, f->fl, ent, n, v, false, at, &second) && enc_b(v, at, false, &b)) {
            em_write(t, &e, at);
            goto lead;
        }
        t->stats.failed++;
        mg_wr32(t->base + v, 0xBF00DEFEu);
        continue;
    lead:
        mg_wr16(t->base + v, (u16)(b >> 16));
        mg_wr16(t->base + v + 2, (u16)b);
    }
    for (i = 0; i < n; i++) {
        const u32 at = ent[i].at;
        t->stats.functions++;
        if (ent[i].piece == at) { t->stats.failed++; mg_wr32(t->base + at, 0xE7F000F0u); continue; }
        mg_wr32(t->base + at, 0xE51FF004u);
        mg_wr32(t->base + at + 4, (t->load + ent[i].piece) | 1);
        t->absolute(t->ctx, at + 4);
    }
    free(ent);
}

void mg_a2t_run(mg_a2t *t)
{
    finder f;
    u32 i, v, sure, callees[512], n = 0;
    memset(&f, 0, sizeof(f));
    memset(&t->stats, 0, sizeof(t->stats));
    t->lo = MG_ALIGN_UP(t->lo, 4);
    t->hi &= ~3u;
    if (t->hi <= t->lo) return;
    f.t = t;
    f.fl = (u8 *)calloc((t->hi - t->lo) >> 2, 1);
    if (!f.fl) return;
    /* What is said to be ARM; then what Thumb code calls so, and the linker's `bx pc`. */
    for (i = 0; i < t->narm; i++) root(&f, t->arm[i]);
    sure = f.nroots;
    for (v = t->lo; v + 4 <= t->hi;) {
        const u32 h = mg_rd16(t->base + v);
        u32 to;
        if ((h >> 11) >= 0x1D) {
            if ((to = blx_target(t, v)) != 0 && in_sections(t, v & ~3u) && in_sections(t, to)) root(&f, to);
            v += (v + 4 < t->hi && has(t->thumb, t->nthumb, v + 2)) ? 2 : 4;
        } else v += 2;
    }
    /* (In every word of its own: the walk above is out of step after a literal pool.) */
    for (v = t->lo; v + 8 <= t->hi; v += 4) {
        const u32 w = rd32(t, v);
        if ((w == 0x46C04778u || w == 0xBF004778u || w == 0xE7FD4778u) && in_sections(t, v)) root(&f, v + 4);
    }
    for (i = 0; i < t->nmaybe; i++) if (has(t->starts, t->nstarts, t->maybe[i])) root(&f, t->maybe[i]);
    for (i = 0; i < f.nroots; i++) {
        const u32 at = f.roots[i];
        int r, tries;
        bool ok;
        if (*fl(&f, at) & F_DATA) continue;
        f.nseen = f.nwork = 0;
        /* (An address inside a function found already: entered there too.) */
        if (*fl(&f, at) & F_INSN) { r = 1; n = 0; }
        else {
            for (tries = 0; (r = follow(&f, at, callees, &n, MG_COUNT(callees))) == 2 && tries < 64; tries++) forget(&f);
            if (r == 2) r = 0;
        }
        ok = r == 1;
        /* (Thumb code read as ARM's begins with any condition: ARM's functions begin without one.) */
        if (ok && i >= sure && rd32(t, at) >> 28 < 14) { f.why = at; ok = false; }
        if (ok && f.nseen && i >= sure && !has(t->starts, t->nstarts, at) && !likely(&f, at)) { f.why = at; ok = false; }
        if (ok) {
            /* One instruction: it stays as it is, and is gone as soon as it is run. */
            const u32 next = at + 4;
            const u32 w0 = rd32(t, at);
            const bool call0 = (w0 & 0x0F000000u) == 0x0B000000u || (w0 & 0xFE000000u) == 0xFA000000u || (w0 & 0x0FFFFFF0u) == 0x012FFF30u;
            if (f.nseen && !(next < t->hi && (*fl(&f, next) & F_INSN))) {
                forget(&f);
                *fl(&f, at) |= F_BAD;
                t->stats.single++;
                { u32 k; for (k = 0; k < n; k++) root(&f, callees[k]); }
                sure = i < sure ? sure : sure;
                continue;
            }
            if (call0 || (next < t->hi && (*fl(&f, next) & (F_TARGET | F_ENTRY))) || (*fl(&f, at) & F_ENTRY) ||
                (at >= t->lo + 4 && (*fl(&f, at - 4) & F_ENTRY)) || (rd32(t, at) & 0x0F000000u) == 0x0F000000u || (rd32(t, next) & 0x0F000000u) == 0x0F000000u) {
                ok = false;
                f.why = next;
            }
        }
        if (!ok) {
            const u32 k = t->stats.refused;
            forget(&f);
            *fl(&f, at) |= F_BAD;
            /* (A look of a call that led to no function is no function refused.) */
            if (i >= sure && !has(t->starts, t->nstarts, at)) continue;
            if (k < 8) { t->stats.refused_at[k] = at; t->stats.refused_for[k] = f.why; }
            t->stats.refused++;
            continue;
        }
        *fl(&f, at) |= F_ENTRY;
        if (t->accepted) t->accepted(t->ctx, at, i < sure ? 0 : 1);
        { u32 k; for (k = 0; k < n; k++) root(&f, callees[k]); }
    }
    /* (A branch may have been found, by a later function, to an entry's second word: that function was refused above only if
       it was the entry. Such a pair is told here, and the entry left with a trap in the second's place by none.) */
    rewrite(&f);
    free(f.fl);
    free(f.work);
    free(f.seen);
    free(f.roots);
}

static int by_value(const void *a, const void *b)
{
    const u32 x = *(const u32 *)a, y = *(const u32 *)b;
    return x < y ? -1 : x > y;
}

void mg_a2t_library(mg_a2t *t, const mg_a2t_elf *l)
{
    u32 *starts = NULL, nstarts = 0, cstarts = 0, *thumb = NULL, nthumb = 0, cthumb = 0;
    u32 *arm = NULL, narm = 0, carm = 0, *maybe = NULL, nmaybe = 0, cmaybe = 0, i, v;
    int k;
    /* These tables can have thousands of entries. Reserve once from their
       known bounds instead of repeatedly growing them while loading. */
    if (l->nexidx && (starts = (u32 *)calloc(l->nexidx, sizeof(u32)))) cstarts = l->nexidx;
    if (l->symtab && l->nsyms && (thumb = (u32 *)calloc(l->nsyms, sizeof(u32)))) cthumb = l->nsyms;
    for (i = 0; i < l->nexidx; i++) {
        const u32 at = (u32)(l->exidx + 8 * i - t->base);
        const u32 w = mg_rd32(l->exidx + 8 * i);
        push(&starts, &nstarts, &cstarts, (at + (u32)((i32)(w << 1) >> 1)) & ~1u);
    }
    for (i = 1; l->symtab && i < l->nsyms; i++) {
        const u8 *s = l->symtab + 16 * i;
        const u32 value = mg_rd32(s + 4);
        if ((s[12] & 15) != 2 || !mg_rd16(s + 14)) continue;          /* a function (STT_FUNC), defined here */
        if (value & 1) push(&thumb, &nthumb, &cthumb, value & ~1u);
        else push(&arm, &narm, &carm, value);
    }
    if (l->init && !(l->init & 1)) push(&arm, &narm, &carm, l->init);
    if (l->fini && !(l->fini & 1)) push(&arm, &narm, &carm, l->fini);
    for (k = 0; k < l->ndata; k++)
        for (v = (l->data[k][0] + 3) & ~3u; v + 4 <= l->data[k][1]; v += 4) {
            u32 p = mg_rd32(t->base + v);
            if (p - t->load < l->vmax) p -= t->load;                  /* relocated already */
            if (!p || (p & 3) || p < t->lo || p >= t->hi) continue;
            push(&maybe, &nmaybe, &cmaybe, p);
        }
    if (nstarts) qsort(starts, nstarts, sizeof(u32), by_value);
    if (nthumb) qsort(thumb, nthumb, sizeof(u32), by_value);
    t->starts = starts;
    t->nstarts = nstarts;
    t->thumb = thumb;
    t->nthumb = nthumb;
    t->arm = arm;
    t->narm = narm;
    t->maybe = maybe;
    t->nmaybe = nmaybe;
    mg_a2t_run(t);
    t->starts = t->thumb = t->arm = t->maybe = NULL;
    t->nstarts = t->nthumb = t->narm = t->nmaybe = 0;
    free(starts);
    free(thumb);
    free(arm);
    free(maybe);
}

u32 mg_a2t_room(const u8 *b, size_t size)
{
    size_t i, n = 0, all = size / 4;
    for (i = 3; i < size; i += 4) n += b[i] >> 4 == 14;
    /* (Thumb code has 14 there in about one word of eight.) */
    return n * 4 > all ? (u32)((n - all / 4) * 10) : 0;
}
