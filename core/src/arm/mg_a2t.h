/* ARM-state code rewritten in Thumb-2 where it stands (arm/mg_a2t.c). */
#ifndef MG_A2T_H
#define MG_A2T_H
#include "../mg_base.h"

typedef struct mg_a2t_stats {
    u32 functions;      /* rewritten: entry points, each with the jump that a caller in either state may take */
    u32 instructions;   /* theirs */
    u32 pieces;         /* instructions that took a piece of the island */
    u32 refused;        /* entry points left in ARM state: something in them is not understood */
    u32 single;         /* functions of one instruction, left: it runs in ARM state and is gone */
    u32 failed;         /* no room or reach for a piece: a trap stands there */
    u32 refused_at[8];  /* the first of them, and the instruction each was refused for */
    u32 refused_for[8];
} mg_a2t_stats;

/*
 * A library's code. Addresses are the file's (vaddr): the byte of `v` is base[v], and it runs at load + v. An island's
 * addresses count from the same base (below it, they wrap).
 */
typedef struct mg_a2t {
    u8 *base;
    u32 load;
    u32 lo, hi;                        /* what is looked at */
    const u32 (*code)[2];              /* the sections of code in it, or none known: all of it */
    int ncode;
    const u32 *starts;                 /* where functions start (.ARM.exidx), ascending */
    u32 nstarts;
    const u32 *thumb;                  /* functions known to be Thumb, ascending */
    u32 nthumb;
    const u32 *arm;                    /* functions known to be ARM (even symbols); */
    u32 narm;
    const u32 *maybe;                  /* even words of relocated data that lie in code: functions, or data among code */
    u32 nmaybe;
    void *ctx;
    bool (*island)(void *ctx, u32 near_v, u32 size, u32 reach, u32 *at);   /* room for a piece; reach 0: anywhere */
    void (*absolute)(void *ctx, u32 at);                                   /* the word at `at` was given an address of the library's own */
    u32 (*tp)(u8 *out, int reg);                                           /* the thread pointer into reg, Thumb, 24 bytes at the most */
    void (*svc)(void *ctx, u32 at);                                        /* a Thumb svc 0 written at `at` */
    void (*accepted)(void *ctx, u32 v, int why);                           /* for the tests; may be NULL */
    mg_a2t_stats stats;
    u32 svc_entry; /* Go: Thumb address of the syscall stack switch, or zero for traps */
} mg_a2t;

void mg_a2t_run(mg_a2t *t);

/* What a mapped ELF library says of its functions, as the file has it: tables of 32-bit words, addresses its own. */
typedef struct mg_a2t_elf {
    const u8 *symtab;                  /* Elf32_Sym; may be NULL */
    u32 nsyms;
    const u8 *exidx;                   /* .ARM.exidx, 8 bytes each */
    u32 nexidx;
    const u32 (*data)[2];              /* its segments that are not code: where pointers to functions may be */
    int ndata;
    u32 vmax;
    u32 init, fini;                    /* DT_INIT and DT_FINI, 0 for none */
} mg_a2t_elf;
/* mg_a2t_run with t's lists (starts, thumb, arm, maybe) made from `elf`. Before or after relocation. */
void mg_a2t_library(mg_a2t *t, const mg_a2t_elf *elf);
/* The tests': one instruction, as it would be at `v`, written out of its place at `at`; its bytes, 0 where it is not understood. */
u32 mg_a2t_one(mg_a2t *t, u32 w, u32 v, u32 at, u8 *out);
/* Bytes of island ARM code among `size` bytes may want, by a look at them. */
u32 mg_a2t_room(const u8 *bytes, size_t size);
#endif
