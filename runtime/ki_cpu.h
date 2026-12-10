// ki_cpu.h — estado de la CPU R4600 y ABI entre el runtime y el código recompilado.
//
// Este header lo incluye TODO el código generado por ki_recomp. Cambiar la estructura
// KiCpu o las firmas de abajo obliga a regenerar (ver KI_ABI_VERSION).
#pragma once
#include <cstdint>
#include <cstring>

#define KI_ABI_VERSION 1

// Mapa físico de Killer Instinct (MAME src/mame/rare/kinst.cpp)
#define KI_RAM1_BASE  0x00000000u
#define KI_RAM1_SIZE  0x00080000u   // 512 KB (incluye los framebuffers en 0x30000 / 0x58000)
#define KI_RAM2_BASE  0x08000000u
#define KI_RAM2_SIZE  0x00800000u   // 8 MB  (código y datos del juego cargados desde el disco)
#define KI_ROM_BASE   0x1FC00000u
#define KI_ROM_SIZE   0x00080000u   // 512 KB U98 (boot + test)

// COP0
enum : int {
    CP0_INDEX = 0, CP0_RANDOM = 1, CP0_ENTRYLO0 = 2, CP0_ENTRYLO1 = 3, CP0_CONTEXT = 4, CP0_PAGEMASK = 5,
    CP0_WIRED = 6, CP0_BADVADDR = 8, CP0_COUNT = 9, CP0_ENTRYHI = 10, CP0_COMPARE = 11, CP0_STATUS = 12,
    CP0_CAUSE = 13, CP0_EPC = 14, CP0_PRID = 15, CP0_CONFIG = 16, CP0_LLADDR = 17, CP0_TAGLO = 28,
    CP0_TAGHI = 29, CP0_ERROREPC = 30,
};
enum : uint32_t {
    SR_IE = 1u << 0, SR_EXL = 1u << 1, SR_ERL = 1u << 2, SR_BEV = 1u << 22, SR_FR = 1u << 26, SR_CU1 = 1u << 29,
};
enum : uint32_t { EXC_INT = 0, EXC_ADEL = 4, EXC_ADES = 5, EXC_SYS = 8, EXC_BP = 9, EXC_RI = 10, EXC_CPU = 11, EXC_OV = 12, EXC_TR = 13 };

struct KiCpu {
    uint64_t r[32];
    uint64_t hi, lo;
    uint32_t pc;              // próxima instrucción (válido en puntos de poll y en el intérprete)
    // intérprete
    uint32_t branch_target;
    uint32_t branch_link;     // dirección de retorno si el salto pendiente es una llamada
    uint8_t  branch_pending;  // la próxima instrucción está en delay slot
    uint8_t  branch_poll;     // al aplicar el salto hay que evaluar un punto de poll
    uint8_t  branch_call;     // el salto pendiente es jal/jalr
    uint8_t  ll_bit;
    // FPU
    uint64_t fpr[32];
    uint32_t fcr31;
    // COP0
    uint64_t cp0[32];
    uint32_t tlb[48][4];      // TLB "decorativa": se guarda pero no traduce (KI corre en kseg0/kseg1)
    // planificador
    int64_t  slice;           // ciclos restantes hasta el próximo evento
    uint64_t cycle_target;    // ciclo absoluto en el que slice llega a 0
    int64_t  count_offset;    // para Count (= ciclos/2 + offset)
    uint8_t  irq_lines;       // líneas externas 0..5 (0 = VBLANK, 1 = IDE)
    // anidamiento de excepciones servidas desde código recompilado
    int32_t  nest_depth;
    uint8_t  eret_pending;
    uint8_t  branch_taken;    // el salto pendiente se tomó (para saltos dentro de delay slots)
    uint8_t  pad[2];
};

// Total de ciclos emulados ejecutados.
inline uint64_t ki_cycles(const KiCpu* c) { return c->cycle_target - (uint64_t)c->slice; }

// Excepciones de control de flujo del host (no del MIPS).
struct KiRedirect {};   // el estado guest cambió de contexto: desenrollar hasta el bucle principal
struct KiQuit {};       // el usuario cerró el juego

// ---------------------------------------------------------------- memoria
extern uint8_t* g_ram1;
extern uint8_t* g_ram2;
extern uint8_t* g_codeline1;   // 1 byte por línea de 64 bytes de RAM1: 1 = contiene código recompilado
extern uint8_t* g_codeline2;   // idem RAM2
extern uint32_t g_code_gen;    // se incrementa cuando se escribe una línea con código recompilado

uint32_t ki_bus_read(uint32_t pa, int size);              // E/S y ROM (size 1,2,4)
void     ki_bus_write(uint32_t pa, uint32_t v, int size);

// Traducción de direcciones. kseg0/kseg1 son directas; kuseg y kseg2/3 pasan por la TLB.
// KI1 mapea con la TLB la página virtual 0 a la paleta del sprite que está dibujando
// (el dibujante hace `lbu idx` + `lh color, 0(idx)`), así que la TLB es imprescindible.
extern uint32_t* g_tlb_map;    // 1 entrada por página virtual de 4 KB: (página física | 1) o 0
uint32_t ki_tlb_miss(uint32_t va);
inline uint32_t ki_pa(uint32_t va) {
    if (va - 0x80000000u < 0x40000000u) return va & 0x1FFFFFFFu;
    uint32_t e = g_tlb_map[va >> 12];
    if (e) return (e & ~0xFFFu) | (va & 0xFFFu);
    return ki_tlb_miss(va);
}

inline uint8_t* ki_ram_ptr(uint32_t pa) {
    if (pa - KI_RAM2_BASE < KI_RAM2_SIZE) return g_ram2 + (pa - KI_RAM2_BASE);
    if (pa < KI_RAM1_SIZE) return g_ram1 + pa;
    return nullptr;
}

inline void ki_note_write(uint32_t pa) {
    if (pa - KI_RAM2_BASE < KI_RAM2_SIZE) { if (g_codeline2[(pa - KI_RAM2_BASE) >> 6]) ++g_code_gen; }
    else if (pa < KI_RAM1_SIZE)           { if (g_codeline1[pa >> 6]) ++g_code_gen; }
}

#define KI_DEFINE_LOAD(name, T, sz) \
    inline T name(KiCpu*, uint32_t va) { \
        uint32_t pa = ki_pa(va); uint8_t* p = ki_ram_ptr(pa); \
        if (p) { T v; memcpy(&v, p, sizeof(T)); return v; } \
        return (T)ki_bus_read(pa, sz); }
KI_DEFINE_LOAD(ki_lbu, uint8_t, 1)
KI_DEFINE_LOAD(ki_lhu, uint16_t, 2)
KI_DEFINE_LOAD(ki_lw,  uint32_t, 4)
#undef KI_DEFINE_LOAD

inline uint64_t ki_ld(KiCpu* c, uint32_t va) {
    return (uint64_t)ki_lw(c, va) | ((uint64_t)ki_lw(c, va + 4) << 32);
}

#define KI_DEFINE_STORE(name, T, sz) \
    inline void name(KiCpu*, uint32_t va, T v) { \
        uint32_t pa = ki_pa(va); uint8_t* p = ki_ram_ptr(pa); \
        if (p) { memcpy(p, &v, sizeof(T)); ki_note_write(pa); return; } \
        ki_bus_write(pa, (uint32_t)v, sz); }
KI_DEFINE_STORE(ki_sb, uint8_t, 1)
KI_DEFINE_STORE(ki_sh, uint16_t, 2)
KI_DEFINE_STORE(ki_sw, uint32_t, 4)
#undef KI_DEFINE_STORE

inline void ki_sd(KiCpu* c, uint32_t va, uint64_t v) { ki_sw(c, va, (uint32_t)v); ki_sw(c, va + 4, (uint32_t)(v >> 32)); }

// ---------------------------------------------------------------- servicios del runtime
// Punto de poll: corre eventos (líneas de video, IDE, timer) y sirve interrupciones.
// resume_pc = dónde continúa el código que llama. Si el guest no vuelve ahí, lanza KiRedirect.
void ki_poll(KiCpu* c, uint32_t resume_pc);
// Llama a una función guest (recompilada si existe y es válida; si no, interpretada).
void ki_call(KiCpu* c, uint32_t target);
// Continúa en el intérprete desde 'target' hasta que la función actual retorne a 'ret'.
void ki_interp_until_return(KiCpu* c, uint32_t target, uint32_t ret, uint32_t sp0);
// Ejecuta una instrucción "simple" (sin control de flujo) con la semántica del intérprete.
void ki_exec_simple(KiCpu* c, uint32_t op, uint32_t pc);
// syscall / break desde código recompilado.
void ki_rec_exception(KiCpu* c, uint32_t code, uint32_t pc);
// eret desde código recompilado.
void ki_eret(KiCpu* c);
bool ki_fpu_cond(KiCpu* c);

// Ayudas para el código generado
#define S32(x) ((uint64_t)(int64_t)(int32_t)(uint32_t)(x))
#define U32(x) ((uint32_t)(x))
#define POLL(c, pc_) do { if ((c)->slice <= 0) ki_poll((c), (pc_)); } while (0)

// Tabla de funciones recompiladas (la genera ki_recomp; si no hay, se usa generated/ki1_empty.cpp)
typedef void (*KiRecFn)(KiCpu*);
struct KiRecEntry {
    uint32_t addr;        // dirección física de entrada
    uint32_t start;       // rango físico [start, end) que cubre el código usado
    uint32_t end;
    uint32_t words_off;   // índice en ki_rec_words del contenido esperado
    KiRecFn  fn;
};
extern const KiRecEntry ki_rec_table[];
extern const uint32_t   ki_rec_count;
extern const uint32_t   ki_rec_words[];
extern const char*      ki_rec_source;   // descripción del snapshot usado para generar
