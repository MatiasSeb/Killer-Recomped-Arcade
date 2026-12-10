// mips.h — decodificación MIPS III (R4600) compartida por runtime, recompilador y herramientas.
// Little-endian (Killer Instinct usa R4600LE).
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace mips {

inline uint32_t OP(uint32_t i)    { return i >> 26; }
inline uint32_t RS(uint32_t i)    { return (i >> 21) & 31; }
inline uint32_t RT(uint32_t i)    { return (i >> 16) & 31; }
inline uint32_t RD(uint32_t i)    { return (i >> 11) & 31; }
inline uint32_t SA(uint32_t i)    { return (i >> 6) & 31; }
inline uint32_t FUNCT(uint32_t i) { return i & 63; }
inline uint32_t IMMU(uint32_t i)  { return i & 0xFFFF; }
inline int32_t  IMMS(uint32_t i)  { return (int16_t)(i & 0xFFFF); }
inline uint32_t TARGET(uint32_t i){ return i & 0x03FFFFFF; }
// formato COP1
inline uint32_t FMT(uint32_t i)   { return (i >> 21) & 31; }
inline uint32_t FT(uint32_t i)    { return (i >> 16) & 31; }
inline uint32_t FS(uint32_t i)    { return (i >> 11) & 31; }
inline uint32_t FD(uint32_t i)    { return (i >> 6) & 31; }

inline uint32_t branch_target(uint32_t pc, uint32_t i) { return pc + 4 + ((uint32_t)IMMS(i) << 2); }
inline uint32_t jump_target(uint32_t pc, uint32_t i)   { return ((pc + 4) & 0xF0000000u) | (TARGET(i) << 2); }

enum class Flow {
    None,        // instrucción normal
    Branch,      // salto condicional relativo (con delay slot)
    BranchLikely,// salto condicional "likely" (anula el delay slot si no se toma)
    BranchLink,  // bltzal/bgezal (condicional con link)
    BranchLinkLikely,
    Jump,        // j
    JumpLink,    // jal
    JumpReg,     // jr
    JumpLinkReg, // jalr
    Eret,
    Syscall,
    Break,
    Invalid,
};

// Clasifica una instrucción según su efecto en el flujo de control.
inline Flow classify(uint32_t i) {
    switch (OP(i)) {
    case 0x00:
        switch (FUNCT(i)) {
        case 0x08: return Flow::JumpReg;
        case 0x09: return Flow::JumpLinkReg;
        case 0x0C: return Flow::Syscall;
        case 0x0D: return Flow::Break;
        default:   return Flow::None;
        }
    case 0x01:
        switch (RT(i)) {
        case 0x00: case 0x01: return Flow::Branch;          // bltz bgez
        case 0x02: case 0x03: return Flow::BranchLikely;    // bltzl bgezl
        case 0x10: case 0x11: return Flow::BranchLink;      // bltzal bgezal
        case 0x12: case 0x13: return Flow::BranchLinkLikely;// bltzall bgezall
        default: return Flow::None;                          // traps
        }
    case 0x02: return Flow::Jump;
    case 0x03: return Flow::JumpLink;
    case 0x04: case 0x05: case 0x06: case 0x07: return Flow::Branch;
    case 0x14: case 0x15: case 0x16: case 0x17: return Flow::BranchLikely;
    case 0x10:
        if ((i & 0x02000000) && FUNCT(i) == 0x18) return Flow::Eret;
        return Flow::None;
    case 0x11:
        if (RS(i) == 0x08) return (RT(i) & 2) ? Flow::BranchLikely : Flow::Branch; // bc1f/t(l)
        return Flow::None;
    default: return Flow::None;
    }
}

inline bool has_delay_slot(Flow f) {
    switch (f) {
    case Flow::Branch: case Flow::BranchLikely: case Flow::BranchLink: case Flow::BranchLinkLikely:
    case Flow::Jump: case Flow::JumpLink: case Flow::JumpReg: case Flow::JumpLinkReg:
        return true;
    default: return false;
    }
}

inline bool is_likely(Flow f) { return f == Flow::BranchLikely || f == Flow::BranchLinkLikely; }

static const char* const kRegNames[32] = {
    "zero","at","v0","v1","a0","a1","a2","a3","t0","t1","t2","t3","t4","t5","t6","t7",
    "s0","s1","s2","s3","s4","s5","s6","s7","t8","t9","k0","k1","gp","sp","fp","ra"};

// Desensamblador compacto (para trazas, comentarios del código generado y ki_tool disasm).
inline std::string disasm(uint32_t pc, uint32_t i) {
    char b[96];
    const char* const* R = kRegNames;
    uint32_t rs = RS(i), rt = RT(i), rd = RD(i), sa = SA(i);
    int32_t simm = IMMS(i); uint32_t uimm = IMMU(i);
    if (i == 0) return "nop";
    switch (OP(i)) {
    case 0x00: {
        static const char* sp[64] = {
            "sll",0,"srl","sra","sllv",0,"srlv","srav","jr","jalr","movz","movn","syscall","break",0,"sync",
            "mfhi","mthi","mflo","mtlo","dsllv",0,"dsrlv","dsrav","mult","multu","div","divu","dmult","dmultu","ddiv","ddivu",
            "add","addu","sub","subu","and","or","xor","nor",0,0,"slt","sltu","dadd","daddu","dsub","dsubu",
            "tge","tgeu","tlt","tltu","teq",0,"tne",0,"dsll",0,"dsrl","dsra","dsll32",0,"dsrl32","dsra32"};
        uint32_t f = FUNCT(i); const char* n = sp[f];
        if (!n) { snprintf(b, sizeof b, ".word 0x%08x", i); break; }
        switch (f) {
        case 0x00: case 0x02: case 0x03: case 0x38: case 0x3A: case 0x3B: case 0x3C: case 0x3E: case 0x3F:
            snprintf(b, sizeof b, "%s %s, %s, %u", n, R[rd], R[rt], sa); break;
        case 0x04: case 0x06: case 0x07: case 0x14: case 0x16: case 0x17:
            snprintf(b, sizeof b, "%s %s, %s, %s", n, R[rd], R[rt], R[rs]); break;
        case 0x08: snprintf(b, sizeof b, "jr %s", R[rs]); break;
        case 0x09: snprintf(b, sizeof b, "jalr %s, %s", R[rd], R[rs]); break;
        case 0x0C: case 0x0D: case 0x0F: snprintf(b, sizeof b, "%s", n); break;
        case 0x10: case 0x12: snprintf(b, sizeof b, "%s %s", n, R[rd]); break;
        case 0x11: case 0x13: snprintf(b, sizeof b, "%s %s", n, R[rs]); break;
        case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
        case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x36:
            snprintf(b, sizeof b, "%s %s, %s", n, R[rs], R[rt]); break;
        default: snprintf(b, sizeof b, "%s %s, %s, %s", n, R[rd], R[rs], R[rt]); break;
        }
        break;
    }
    case 0x01: {
        static const char* ri[32] = {"bltz","bgez","bltzl","bgezl",0,0,0,0,"tgei","tgeiu","tlti","tltiu","teqi",0,"tnei",0,
                                     "bltzal","bgezal","bltzall","bgezall",0,0,0,0,0,0,0,0,0,0,0,0};
        const char* n = ri[rt];
        if (!n) snprintf(b, sizeof b, ".word 0x%08x", i);
        else if (rt < 4 || rt >= 16) snprintf(b, sizeof b, "%s %s, 0x%08x", n, R[rs], branch_target(pc, i));
        else snprintf(b, sizeof b, "%s %s, %d", n, R[rs], simm);
        break;
    }
    case 0x02: snprintf(b, sizeof b, "j 0x%08x", jump_target(pc, i)); break;
    case 0x03: snprintf(b, sizeof b, "jal 0x%08x", jump_target(pc, i)); break;
    case 0x04: case 0x05: case 0x14: case 0x15: {
        static const char* n4[] = {"beq","bne"}; static const char* n14[] = {"beql","bnel"};
        const char* n = OP(i) < 0x10 ? n4[OP(i) & 1] : n14[OP(i) & 1];
        snprintf(b, sizeof b, "%s %s, %s, 0x%08x", n, R[rs], R[rt], branch_target(pc, i)); break;
    }
    case 0x06: case 0x07: case 0x16: case 0x17: {
        static const char* n[] = {"blez","bgtz"}; static const char* nl[] = {"blezl","bgtzl"};
        snprintf(b, sizeof b, "%s %s, 0x%08x", OP(i) < 0x10 ? n[OP(i) & 1] : nl[OP(i) & 1], R[rs], branch_target(pc, i)); break;
    }
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x18: case 0x19: {
        const char* n = OP(i)==0x08?"addi":OP(i)==0x09?"addiu":OP(i)==0x0A?"slti":OP(i)==0x0B?"sltiu":OP(i)==0x18?"daddi":"daddiu";
        snprintf(b, sizeof b, "%s %s, %s, %d", n, R[rt], R[rs], simm); break;
    }
    case 0x0C: case 0x0D: case 0x0E: {
        const char* n = OP(i)==0x0C?"andi":OP(i)==0x0D?"ori":"xori";
        snprintf(b, sizeof b, "%s %s, %s, 0x%x", n, R[rt], R[rs], uimm); break;
    }
    case 0x0F: snprintf(b, sizeof b, "lui %s, 0x%x", R[rt], uimm); break;
    case 0x10: {
        if (i & 0x02000000) {
            const char* n = "cop0";
            switch (FUNCT(i)) { case 1: n="tlbr"; break; case 2: n="tlbwi"; break; case 6: n="tlbwr"; break; case 8: n="tlbp"; break; case 0x18: n="eret"; break; }
            snprintf(b, sizeof b, "%s", n);
        } else {
            const char* n = rs==0?"mfc0":rs==1?"dmfc0":rs==4?"mtc0":rs==5?"dmtc0":"cop0?";
            snprintf(b, sizeof b, "%s %s, $%u", n, R[rt], rd);
        }
        break;
    }
    case 0x11: {
        if (rs == 8) { static const char* n[] = {"bc1f","bc1t","bc1fl","bc1tl"}; snprintf(b, sizeof b, "%s 0x%08x", n[rt & 3], branch_target(pc, i)); }
        else if (rs < 16) {
            const char* n = rs==0?"mfc1":rs==1?"dmfc1":rs==2?"cfc1":rs==4?"mtc1":rs==5?"dmtc1":rs==6?"ctc1":"cop1?";
            snprintf(b, sizeof b, "%s %s, $f%u", n, R[rt], rd);
        } else {
            static const char* fn[64] = {"add","sub","mul","div","sqrt","abs","mov","neg","round.l","trunc.l","ceil.l","floor.l","round.w","trunc.w","ceil.w","floor.w",
                0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,"cvt.s","cvt.d",0,0,"cvt.w","cvt.l",0,0,0,0,0,0,0,0,0,0,
                "c.f","c.un","c.eq","c.ueq","c.olt","c.ult","c.ole","c.ule","c.sf","c.ngle","c.seq","c.ngl","c.lt","c.nge","c.le","c.ngt"};
            const char* fm = rs==16?"s":rs==17?"d":rs==20?"w":rs==21?"l":"?";
            const char* n = fn[FUNCT(i)];
            if (!n) snprintf(b, sizeof b, ".word 0x%08x", i);
            else snprintf(b, sizeof b, "%s.%s $f%u, $f%u, $f%u", n, fm, FD(i), FS(i), FT(i));
        }
        break;
    }
    case 0x2F: snprintf(b, sizeof b, "cache 0x%x, %d(%s)", rt, simm, R[rs]); break;
    default: {
        static const char* mem[64] = {0};
        static bool init = false;
        if (!init) {
            const char** m = const_cast<const char**>(mem);
            m[0x1A]="ldl"; m[0x1B]="ldr"; m[0x20]="lb"; m[0x21]="lh"; m[0x22]="lwl"; m[0x23]="lw"; m[0x24]="lbu"; m[0x25]="lhu";
            m[0x26]="lwr"; m[0x27]="lwu"; m[0x28]="sb"; m[0x29]="sh"; m[0x2A]="swl"; m[0x2B]="sw"; m[0x2C]="sdl"; m[0x2D]="sdr";
            m[0x2E]="swr"; m[0x30]="ll"; m[0x31]="lwc1"; m[0x34]="lld"; m[0x35]="ldc1"; m[0x37]="ld"; m[0x38]="sc"; m[0x39]="swc1";
            m[0x3C]="scd"; m[0x3D]="sdc1"; m[0x3F]="sd";
            init = true;
        }
        const char* n = mem[OP(i)];
        if (!n) snprintf(b, sizeof b, ".word 0x%08x", i);
        else if (OP(i) == 0x31 || OP(i) == 0x35 || OP(i) == 0x39 || OP(i) == 0x3D)
            snprintf(b, sizeof b, "%s $f%u, %d(%s)", n, rt, simm, R[rs]);
        else snprintf(b, sizeof b, "%s %s, %d(%s)", n, R[rt], simm, R[rs]);
        break;
    }
    }
    return b;
}

} // namespace mips
