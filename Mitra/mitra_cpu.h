/* mitra_sys.c: CII Mitra 15/30 Simulator SCP Interface
 * adapted from sds_sys.c
 * 
 * Copyright (c) 2026, Jean-Pierre Le Rouzic
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
#ifndef MITRA_CPU_H
#define MITRA_CPU_H

#include <stdio.h>
#include <stdbool.h>
#include "mitra_defs.h"

/* ========== Constants and Definitions ========== */
#define PCQ_SIZE        64
#define PCQ_MASK        (PCQ_SIZE - 1)
#define PCQ_ENTRY       pcq[pcq_p = (pcq_p - 1) & PCQ_MASK] = pc

#define HIST_XCT        1
#define HIST_INT        2
#define HIST_TRP        3
#define HIST_MIN        64
#define HIST_MAX        65536
#define HIST_NOEA       0x40000000

/* Unit flags 
 * Define as (1 << (UNIT_V_UF + n)) so they don’t collide with SIMH’s own low flag bits.
 * Custom flags must use the user-flag area (bit 16+)
*/
#define UNIT_MSIZE      (1 << (UNIT_V_UF + 0))
#define UNIT_EXTINS     (1u << (UNIT_V_UF + 1))
#define UNIT_FP         (1u << (UNIT_V_UF + 2))
#define UNIT_MULDIV     (1u << (UNIT_V_UF + 3))
#define UNIT_HSINT      (1u << (UNIT_V_UF + 4))
/*
#define UNIT_MSIZE      (0x8000)
#define UNIT_EXTINS     (0x4000)
#define UNIT_FP         (0x2000)
#define UNIT_MULDIV     (0x1000)
#define UNIT_HSINT      (0x0800)
*/
/* Memory sizes (in words) */
#define MEM_4K          4096
#define MEM_8K          8192
#define MEM_16K         16384
#define MEM_32K         32768
#define MAX_MEM_WORDS   32768
#define MAX_MEM_BYTES   (MAX_MEM_WORDS * 2)

/* Condition code bits (per manual section II-6) */
#define CC_CARRY        0x0001    /* C = 1: zero result or equality */
#define CC_OVERFLOW     0x0002    /* O = 1: negative result or A < operand */
#define CC_ZERO         0x0004    /* Internal: result zero */
#define CC_NEG          0x0008    /* Internal: result negative */

/* Addressing modes - Class 0 (manual page 5-1, 5-2) */
#define AM_DL           0   /* Direct Local: Y = (L) + D */
#define AM_IL           1   /* Indirect Local: Y = G' + ((L) + D) */
#define AM_ILX          2   /* Indirect Local Indexed: Y = G' + ((L) + D) + (X) */
#define AM_DG           4   /* Direct General: Y = (G) + D */
#define AM_IGX          5   /* Indirect General Indexed: Y = G' + ((G) + D) + (X) */
#define AM_P            6   /* Parameter (immediate): operand = D */
#define AM_PX           7   /* Parameter Indexed (class 1 only) */

/* Addressing modes - Class 2 (manual page 5-3) */
#define AM_RP           6   /* Relative Plus: Y = (P) + 2D */
#define AM_RM           7   /* Relative Minus: Y = (P) - 2D */

/* Instruction format decoding */
#define I_MODE_MASK     0xE000
#define I_MODE_SHIFT    13
#define I_OPCODE_MASK   0x1F00
#define I_OPCODE_SHIFT  8
#define I_GROUP_SHIFT   9
#define I_DISP_MASK     0x00FF

/* G’ = G in slave mode and G' = 0 in master mode */
#define GPRIME ((cpu_state.MS) ? 0 : cpu_state.reg_G)

/* Make code ready for virtual memory as in Mitra-125 and following models */
#define VA_TO_PA(va) ((va) & 0x7FFF)

/* ========== Trap and Suspension Constants ========== */
/* Trap causes (Section II-8.3) */
#define TRAP_VM         0   /* Mode violation */
#define TRAP_PM         1   /* Memory protection violation */
#define TRAP_AI         2   /* Non-existing address */
#define TRAP_PA         3   /* Parity error */
#define TRAP_II         4   /* Invalid instruction */
#define TRAP_ES         5   /* I/O error */
#define TRAP_WD         6   /* Watchdog timer */

/* Suspension levels (Section II-8.2) */
#define SUSP_STACK_DEPTH    4
#define SUSP_INTERNAL_TRAP  0
#define SUSP_INTERNAL_IT    1
#define SUSP_INTERNAL_PANEL 2
#define SUSP_INTERNAL_PWR   3

/* ========== Type Definitions ========== */
/* double_to_mitra() reports whether the conversion from standard double float to Mitra-15's float format succeeded, 
* and if not, in which direction it failed.
*/
typedef enum {
    MITRA_FP_OK        = 0,   /* representable, non-zero */
    MITRA_FP_ZERO      = 1,   /* value is zero */
    MITRA_FP_OVERFLOW  = 2,   /* |v| too large */
    MITRA_FP_UNDERFLOW = 3   /* |v| too small but non-zero */
} fp_status_t;

typedef struct {
	    uint16 U_reg;     /* Universal register */
	    uint8 J_reg;     /* J register (bits 0-4 block selector: bits 5 to 7 register, MITRA 15S_15M/15 Manuel de microprogrammation) */
	    uint16 T_reg;     /* T register (micro-PC) */
	    uint8  B_ind;     /* B indicator */
	    uint8  Tz_ind;    /* Tz indicator */
	    uint8  To_ind;    /* To indicator */
	    uint8  Ao_ind;    /* Ao indicator */
	    uint16 saved_bloc; /* Saved register block */
	} SuspContext;

/* Memory but byte addressable */
extern uint16 M[MAX_MEM_WORDS]; // SIMH uses t_addr for addresses and t_value for values.
/* Memory protection */
extern bool MP[MAX_MEM_WORDS]; // One bit for each address

/* Single structure holds ALL CPU state - for REG table */
#define REG_BLOCS 8 // Number of register blocks
typedef struct {
/* 
 * CPU registers 
 * Each register has a unique address from 0 to 63 (or 127)
 * A high-speed interrupt causes an automatic switching of the register block. 
 * In the new block, the registers have then the same assignment as in block 0, but for other programs.
 * A complex semantic was tried (cpu_state.reg_block[cpu_state.curr_bloc].A) but it didn't compiled correctly by messing with with REG cpu_reg[] structure.
 * So now operation in the simulator occurs on a set of shim registers that are made pointing to the correct block.
 * V and W are used by micro-programs.
 */

    // Register aliases are always loaded with the current block, whether block 0 or another (case of fast interrupt)				
    // they are used because fast interrupts swaps block 0 with another block to spare saving the registers
    // This helps when reading code
    // reg_P is at index 0 and reg_W at index 7
    uint16 reg_P, reg_L, reg_G, reg_A, reg_E, reg_X ;
    uint16 reg_V /* reg 6 */, reg_W;
    
    // These are never swapped, they are always in block 1
    uint16 reg_8; /* niveau de la tâche en cours R8 = 2 × level */									// | 
    uint16 reg_cnt_MAE,  reg_curr_MAE, reg_Work_MAE; /* mémoire de voie au télétype de service (ASR 33 ou MAE) */	// | => Alias of bloc 1 of 8 registers
    uint16 reg_12; /* adresse du bloc programme en cours d'utilisation */						// |
    uint16 reg_NC1, reg_NC2, reg_NC3;	/* not important for SIMH */							// |
    
    uint8 C, OV;
        
    uint16 reg_block[REG_BLOCS][8]; // Used in case of fast interrupt
    
    uint8 J_reg;     /* J register (bits 0-4 block selector: bits 5 to 7 register, MITRA 15S_15M/15 Manuel de microprogrammation) */

    /* System registers */
    uint16 S ; // Memory address registers, bit 15 is always set to '0'
    uint16 M ; // Receives the transferred memory word
    uint16 U; //  not used by instruction set
    uint16 MREG;
   
    /*
    * Normal or "slave" mode, Priviledged or "master" mode
    * In normal mode (MS = 0), priviledged instructions cannot be executed and any attempt to execute such an instruction causes: A "mode violation" trap. 
    * MS indicator is reset.
    * In master mode (MS = 1) all instructions, whether priviledged or not, are executable. 
    * The various OSes are examples of programs which must be executed in master mode. (See CSV and RSV instructions).
    * It should be noted that addressing modes are different in master and slave modes (see Chapter V "Addressing modes") to provide absolute addressing capability.
    */
    bool MS; // Master/slave
    bool MA; // If interrupt mask is set to 1: all interrupt levels are masked
    bool PR; // Access to protected areas
    
    /* Interrupt/High speed Interrupt/Suspension/Trap state */
    uint32 intrpt_pending;	/* 32-bit bit map of pending interrupts, set by devices, cleared when the interrupt is taken */
//    int16 curr_int_lvl;     /* Current interrupt level sould be reg_8 */
    t_bool high_speed;  /* TRUE if high-speed interrupt */
    int32 int_reqhi;         /* Highest pending interrupt level */
    
    /* Suspension request bits (32 levels, 8 per stack level) */
    uint32 susp_req_bits;
    uint16 susp_active_level;
    t_bool susp_pending;
    
    /* Trap state */
    uint16 trp_req_bits;      /* Trap request bits */
    t_bool trap_pending;
    uint16 trap_cause;
    uint16 trap_P;  /* Saved PC for trap */
    
    /* Front panel / CPU control state */
    uint8 cpu_mode; // The MITRA 15/20 can have an optional instruction set MC2, MITRA 15/30 may also have MC3 (Minibus/IOP)
    int cpu_running; /* 1 = running, 0 = stopped */
    int interrupts_enabled;
    int routing_enabled;
    uint16 panel_addr_lights;
    uint16 panel_data_lights;
    /* Suspension stack - 4 levels deep */
    SuspContext SuspensionStack[SUSP_STACK_DEPTH];
} CPU_STATE;

/* Global CPU state instance */
extern CPU_STATE cpu_state;

typedef struct {
    uint32 typ;
    uint16 P;
    uint16 A;
    uint16 E;
    uint16 X;
    uint16 L;
    uint16 G;
    uint16 S;
    uint16 ir; // Instruction register, useful for history or debug
    uint8 C;
    uint8 OV;
    uint8 MS;
    uint16 MA;
    uint16 PR;
    uint16 MREG;
    uint16 U, V, W;
    uint32 ea;
} InstHistory;

/* ========== Function Prototypes ========== */
extern void io_suspension_dispatch(uint16 susp_level);

t_value read_word(t_addr va);
void write_word(t_addr va, t_value val);
uint8 read_byte(t_addr va);
void write_byte(t_addr va, uint8 val);
static uint16 add16(uint16 a, uint16 b, uint16 * carry, uint16 * overflow);
static uint16 sub16(uint16 a, uint16 b, uint16 * carry, uint16 * overflow);
void set_condition_codes_load(uint16 result);
static void set_condition_codes_compare(uint16 a, uint16 b, uint16 result);
static void set_condition_codes_arithmetic(uint16 result, uint16 carry, uint16 overflow);
static void mul32(uint16 a, uint16 b, uint16 * high, uint16 * low);
static int div32(uint16 high, uint16 low, uint16 divisor, uint16 * quot, uint16 * rem);
static fp_status_t double_to_mitra(double v, uint16 *A, uint16 *E);
static double mitra_to_double(uint16 A, uint16 E);
const char *mitra_trap_name(int trap);
int mitra_resolve_trap_cause(uint32 trp_req_bits);

/* Enhanced trap and suspension functions */
t_stat mitra_trap(int trap, uint16 pc);
t_stat mitra_suspension_request(uint16 susp_level);
t_stat mitra_suspension_process(void);
t_stat mitra_interrupt_accept(uint16 int_level, t_bool high_speed);
t_stat mitra_interrupt_return(t_bool high_speed);
t_stat cpt_lookup(uint16 level, uint16 *ctx_ptr_out);
uint16 set_indicators();
void load_indicators_from_block(uint16 ind_word);
void load_from_reserved_block(uint16 block);
void load_CTX_from_mem(uint16 ctx_ptr);

t_stat set_cc(void);
t_stat cpu_ex(t_value * vptr, t_addr addr, UNIT * uptr, int32 sw);
t_stat cpu_dep(t_value val, t_addr addr, UNIT * uptr, int32 sw);
t_stat cpu_reset(DEVICE * dptr);
t_bool cpu_is_pc_a_subroutine_call(t_addr ** ret_addrs);
t_stat cpu_set_size(UNIT * uptr, int32 val, CONST char * cptr, void * desc);
t_stat cpu_set_type(UNIT * uptr, int32 val, CONST char * cptr, void * desc);
void inst_hist(uint32 inst, uint32 pc, uint32 typ);
t_stat rtc_inst(uint32 inst);
t_stat rtc_svc(UNIT * uptr);
t_stat rtc_reset(DEVICE * dptr);
t_stat rtc_set_freq(UNIT * uptr, int32 val, CONST char * cptr, void * desc);
t_stat rtc_show_freq(FILE * st, UNIT * uptr, int32 val, CONST void * desc);
uint32 RelocC(int32 va, int32 sw);
t_stat cpu_set_hist(UNIT * uptr, int32 val, CONST char * cptr, void * desc);
t_stat cpu_show_hist(FILE * st, UNIT * uptr, int32 val, CONST void * desc);
void panel_reset(void);
void mitra_log_regs(const char *label);
uint16 Complex_Mem_OP_Reg_To_Reg(uint8 opcode, uint16 inst, t_addr target_address, t_value mem_value);
void group_3_shift_PX(uint16 inst, uint32 mode);
uint16 set_register(uint16 inst, uint32 mode);
uint16 test_and_set(uint32 mode, t_addr target_address);
uint16 shift_instr(uint16 inst, uint32 mode, t_addr target_address);
uint16 load_mem_protect(uint32 mode, t_addr target_address);
uint16 case_instr_LDR(uint16 inst);
void call_section(t_addr target_address);
void CSV_instr(t_addr target_address);
void group_3_shift_DL(uint16 inst, uint32 mode);
uint16 string_proc(uint16 inst, uint32 mode, t_addr target_address);
uint16 floating_inst(uint16 inst, uint32 mode, t_addr target_address);
uint16 shift_lls(uint16 val, int count);
uint16 shift_rls(uint16 val, int count);
uint16 shift_sas(uint16 val, int count);
uint16 shift_srcs(uint16 val, int count);
uint16 shift_slcs(uint16 val, int count);
void shift_lld(uint16* E, uint16* A, int count);
void shift_rld(uint16* E, uint16* A, int count);
void shift_sad(uint16* E, uint16* A, int count);
void shift_lcd(uint16* E, uint16* A, int count);
void shift_rcd(uint16* E, uint16* A, int count);
void instr_LDR(uint16 reg_block, uint16 reg_num);
void instr_STR(uint16 reg_block, uint16 reg_num);
uint16 F4MasterInst(uint16 mode, uint16 opcode);

#endif
