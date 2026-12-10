// rec_empty.cpp — tabla vacía: se usa cuando todavía no se generó código con ki_recomp.
// En ese caso todo corre en el intérprete (útil para la primera captura).
#include "ki_cpu.h"

const KiRecEntry ki_rec_table[1] = {{0, 0, 0, 0, nullptr}};
const uint32_t ki_rec_count = 0;
const uint32_t ki_rec_words[1] = {0};
const char* ki_rec_source = "sin código recompilado (intérprete)";
