/* mitra_cpu.c: CII Mitra 15 CPU simulator for SIMH
 *
 * Based on MITRA 15 Reference Manual (CII, 1973) and documents in Patrick Chour's website
 * 
 * MITRA 15 is built around a core memory the capacity which can be extended by 4K 16-bit words blocks. 
 * This core memory has four access ports for connecting up to four processing units or direct memory access controllers.
 * Each processing unit is a 16-bit word-addressable computer with:
 * - 16-bit word size
 * - Byte-addressable (even addresses = word boundaries)
 * - Up to 32K words of memory, the bit 0 of program counter is always at 0.
 * - 86 instructions (Mitra-15/30)
 * - 32 interrupt levels
 * - Master/Slave modes with memory protection
 * - Interrupt, fast interrupt, suspension, and trap support
 *
 * Inspired the SDS 940 CPU and other SDS sigma simulators
 * CII employed many SDS engineers as it sold SDS' Sigma 7 under the name 10070, SDS 940 CPU look enough similar to the Mitra-15.
 * Yet Mitra-15 has original features like interruption branching in microcode and multiprocessing, it uses TTL CIs and indeed it's a 16 bits not 24 bits computer.
 * Another streakingly similar computer to the Mitra-15 is the Honeywell 316 computer, Honeywell bought SDS's computer line and CII a few years after Mitra's design.
 * 

   Copyright (c) 2026, Jean-Pierre Le Rouzic contact@padiracinnovation.org

   Permission is hereby granted, free of charge, to any person obtaining a
   copy of this software and associated documentation files (the "Software"),
   to deal in the Software without restriction, including without limitation
   the rights to use, copy, modify, merge, publish, distribute, sublicense,
   and/or sell copies of the Software, and to permit persons to whom the
   Software is furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in
   all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
   ROBERT M SUPNIK BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
   IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
   CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

   Except as contained in this notice, the name of Robert M Supnik shall not be
   used in advertising or otherwise to promote the sale, use or other dealings
   in this Software without prior written authorization from Robert M Supnik.
*/


#include <stdbool.h>
#include "mitra_defs.h"
#include "mitra_cpu.h"
#include "mitra_io.h"

#define PCQ_SIZE        64                              /* must be 2**n */
#define PCQ_MASK        (PCQ_SIZE - 1)
#define PCQ_ENTRY       pcq[pcq_p = (pcq_p - 1) & PCQ_MASK] = pc

#define HIST_XCT        1                               /* instruction */
#define HIST_INT        2                               /* interrupt cycle */
#define HIST_TRP        3                               /* trap cycle */
#define HIST_MIN        64
#define HIST_MAX        65536
#define HIST_NOEA       0x40000000

/* Main memory */
uint16 M[MAX_MEM_WORDS];
bool MP[MAX_MEM_WORDS];
uint32 MEMsize = MEM_32K;

/* CPU state */
CPU_STATE cpu_state;

uint32 xfr_req = 0;                                     /* xfr req */
uint32 ion = 0;                                         /* int enable */
uint32 ion_defer = 0;                                   /* int defer */
uint32 int_req = 0;                                     /* int requests */
uint32 cpu_mode = MODE_MC1;                             /* normal mode */
uint32 mon_usr_trap = 0;                                /* mon-user trap */
uint32 bpt;                                             /* breakpoint switches */
uint32 alert;                                           /* alert dispatch */
int32 ind_lim = 32;                                     /* indirect limit */
int32 exu_lim = 32;                                     /* EXU limit */
int32 cpu_astop = 0;                                    /* address stop */
int32 stop_invins = 1;                                  /* stop inv inst */
int32 stop_invdev = 1;                                  /* stop inv dev */
int32 stop_inviop = 1;                                  /* stop inv io op */
uint16 pcq[PCQ_SIZE] = { 0 };                           /* PC queue */
int32 pcq_p = 0;                                        /* PC queue ptr */
REG *pcq_r = NULL;                                      /* PC queue reg ptr */
int32 hst_p = 0;                                        /* history pointer */
int32 hst_lnt = 0;                                      /* history length */
uint32 hst_exclude = MODE_EXCL;                          /* cpu_mode excluded from history */
InstHistory *hst = NULL;                                /* instruction history */
int32 rtc_pie = 0;                                      /* rtc pulse ie */
int32 rtc_tps = 60;                                     /* rtc ticks/sec */
t_bool high_speed = FALSE;  /* TRUE if high-speed interrupt */

static BRKTYPTAB cpu_breakpoints[] = {
    BRKTYPE('E', "Execute Instruction"),
    { 0 }
};

static uint16 PChistpoint = 0;
static uint16 PChistory[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
void is_loop_P(uint16 inst, uint16 PC);

t_stat cpu_ex (t_value *vptr, t_addr addr, UNIT *uptr, int32 sw);
t_stat cpu_dep (t_value val, t_addr addr, UNIT *uptr, int32 sw);
t_stat cpu_reset (DEVICE *dptr);
t_bool cpu_is_pc_a_subroutine_call (t_addr **ret_addrs);
// t_stat cpu_set_size (UNIT *uptr, int32 val, CONST char *cptr, void *desc);
t_stat cpu_set_size(UNIT *uptr, int32 val, CONST char *cptr, void *desc);

t_stat cpu_show_size(FILE *st, UNIT *uptr, int32 val, CONST void *desc);
t_stat cpu_set_hist (UNIT *uptr, int32 val, CONST char *cptr, void *desc);
t_stat cpu_show_hist (FILE *st, UNIT *uptr, int32 val, CONST void *desc);
t_stat EaSh (uint32 wd, uint32 *va);
t_stat Read (uint32 va, uint32 *dat);
t_stat Write (uint32 va, uint32 dat);
uint32 api_findreq (void);
void api_dismiss (void);
t_stat one_inst (uint16 inst, uint16 pc, uint32 mode, uint16 *trappc);
void inst_hist (uint32 inst, uint32 pc, uint32 typ);
t_stat rtc_inst (uint32 inst);
t_stat rtc_svc (UNIT *uptr);
t_stat rtc_reset (DEVICE *dptr);
t_stat rtc_set_freq (UNIT *uptr, int32 val, CONST char *cptr, void *desc);
t_stat rtc_show_freq (FILE *st, UNIT *uptr, int32 val, CONST void *desc);
int get_highest_interrupt(void);
t_stat cpu_set_fp(UNIT *uptr, int32 val, CONST char *cptr, void *desc);

extern t_bool io_init (void);
extern t_stat op_wyim (uint32 inst, uint32 *dat);
extern t_stat op_miwy (uint32 inst, uint32 dat);
extern t_stat op_pin (uint32 *dat);
extern t_stat op_pot (uint32 dat);
extern t_stat op_eomd (uint32 inst);
extern t_stat op_sks (uint32 inst, uint32 *skp);

/* CPU data structures

   cpu_dev      CPU device descriptor
   cpu_unit     CPU unit descriptor
   cpu_reg      CPU register list
   cpu_mod      CPU modifiers list
*/

UNIT cpu_unit = {
//   UDATA(NULL, UNIT_FIX + UNIT_BINK, MAX_MEM_WORDS)
//   UDATA(NULL, UNIT_FIX + UNIT_BINK + UNIT_MULDIV, MAX_MEM_WORDS) // Has optional divide
//   UDATA(NULL, UNIT_FIX + UNIT_BINK + UNIT_MULDIV + UNIT_EXTINS + UNIT_FP, MAX_MEM_WORDS) // Has instruction extended set plus floating point
     UDATA(NULL, UNIT_FIX + UNIT_BINK + UNIT_MULDIV + UNIT_EXTINS + UNIT_FP, MAX_MEM_WORDS)
};

/*
* The SIMH macros are used in dialog with user, they work as follows:
*    FLDATA(name, var, reset) - For 1-bit boolean flags (uses a single bit in the register)
*    ORDATA(name, var, width) - For numeric values that can be any width (1-32 bits)
*    DRDATA(name, var, width) - For display-only numeric values
*
* SIMH upper-cases the name you type, so register table must never defines names in lowercase (HRDATA(reg_8, …)
*/
REG cpu_reg[] = {
    { HRDATA(P, cpu_state.reg_P, 16) }, // The order is important. HRDATA (not ORDATA): P must
                                         // be entered/displayed in hex to match cpu_dev's aradix=16.
                                         // ORDATA defaults to radix 8, so e.g. "RUN 100" was being
                                         // parsed as octal 100 = 0x40 instead of hex 0x100.
    { HRDATA(L, cpu_state.reg_L, 16) },
    { HRDATA(G, cpu_state.reg_G, 16) },
    { HRDATA(A, cpu_state.reg_A, 16) },
    { HRDATA(E, cpu_state.reg_E, 16) },
    { HRDATA(X, cpu_state.reg_X, 16) },
    { HRDATA(V, cpu_state.reg_V, 16) },
    { HRDATA(W, cpu_state.reg_W, 16) },
    { HRDATA(R8, cpu_state.reg_8, 16) },    
    
    { FLDATA(C, cpu_state.C, 0) },
    { FLDATA(OV, cpu_state.OV, 0) },
    { FLDATA(MS, cpu_state.MS, 0) },
    { FLDATA(MA, cpu_state.MA, 0) },
    { FLDATA(PR, cpu_state.PR, 0) },
    
    { HRDATA(MREG, cpu_state.MREG, 18) },
    { HRDATA(S, cpu_state.S, 16) },
    { HRDATA(U, cpu_state.U, 16) },
    
    /* Use separate variables for interrupt state instead of struct member */
    { HRDATA(SUSP_REQ, cpu_state.susp_req_bits, 32) },
    { HRDATA(SUSP_LVL, cpu_state.susp_active_level, 5) },
    { HRDATA(TRP_REQ, cpu_state.trp_req_bits, 16) },
    { HRDATA(CPU_MODE, cpu_state.cpu_mode, 2) },
    
    { HRDATA(PANEL_ADDR, cpu_state.panel_addr_lights, 16) },
    { HRDATA(PANEL_DATA, cpu_state.panel_data_lights, 16) },
    
    { FLDATA(CPU_RUNNING, cpu_state.cpu_running, 0) },
    { FLDATA(INT_ENABLED, cpu_state.interrupts_enabled, 0) },
    { NULL }
    };

/* 
 * These wrappers integrate with the SIMH command parser to the device's MTAB (modifier table).
 */
MTAB cpu_mod[] = {
    { UNIT_MSIZE,  4096, "4K", "4K", &cpu_set_size },
    { UNIT_MSIZE,  8192, "8K", "8K", &cpu_set_size },
    { UNIT_MSIZE, 12288, "12K", "12K", &cpu_set_size },
    { UNIT_MSIZE, 16384, "16K", "16K", &cpu_set_size },
    { UNIT_MSIZE, 24576, "24K", "24K", &cpu_set_size },
    { UNIT_MSIZE, 32768, "32K", "32K", &cpu_set_size },

    { MTAB_XTD|MTAB_VDV|MTAB_NMO|MTAB_SHP, 0, "HISTORY", "HISTORY",
      &cpu_set_hist, &cpu_show_hist, NULL, "Instruction history" },
    { MTAB_XTD|MTAB_VDV, MODE_MC1, "MC1", NULL, &cpu_set_type, NULL, NULL,
      "Basic instruction set (Mitra-15/20)" },
    { MTAB_XTD|MTAB_VDV, MODE_MC2, "MC2", NULL, &cpu_set_type, NULL, NULL,
      "Extended instruction set (Mitra-15/30)" },
    { MTAB_XTD|MTAB_VDV, MODE_MC3, "MC3", NULL, &cpu_set_type, NULL, NULL,
      "IOP instruction set" },
    { MTAB_XTD|MTAB_VDV, 1, "FP", "NOFP", &cpu_set_fp, NULL, NULL,
      "Enable/disable floating point" },
    { 0 }
};

// For CPU (dummy)
t_stat io_rwd_m0(uint16 inst, t_bool is_write) {
	return 0;
}

dib_t cpu_dib = {
    0,                  // dva (not used for RD/WD, or set to a dummy channel/dev)
    NULL,               // disp (not used for RD/WD)
    0x0,               // dio: The "Mode" this device claims
    io_rwd_m0     	// dio_disp: The handler function
};

static DEBTAB cpu_deb[] = {
    { "REG",  DBG_REG,   "register accesses"     },
    { "CMD",  DBG_CMD,   "SCP command entry"     },
    { "CPU",  DBG_CPU,   "instruction execution" },
    { "MEM",  DBG_MEM,   "memory accesses"       },
    { "IO",   DBG_IO,    "I/O instructions"      },
    { "INST", DBG_INST,  "instruction trace"     },
    { "TRAP", DBG_TRAP,  "trap dispatch"         },
    { NULL,   0,         NULL }
};

DEVICE cpu_dev = {
	"CPU", 			// device name
	&cpu_unit, 		// pointer to array of UNIT structures
	cpu_reg, 		// pointer to array of REG structures
	cpu_mod,		// pointer to array of MTAB structures
	1, 		// number of units in this device
	16, 		// radix for input and display of device addresses (hexadecimal)
	16, 		// # of bits of address field
	2, 		// increment between device addresses, Mitra-15 is byte-addressable with even addresses = word boundaries
	16, 		// radix for input and display of device data (hexadecimal)
	16, 		// width in bits of device data
	&cpu_ex, 		// address to examine
	&cpu_dep, 		// address to deposit
	&cpu_reset,		// address of reset routine
	NULL, 			// address of bootstrap routine (In the Mitra there is no bootstrapping code at power up, the operator has to use the keyboard)
	NULL, 			// address of attach routine, the CPU is always attached
	NULL, 			// address of detach routine
	&cpu_dib, 			// ctxt: address of VM-specific device context table
	DEV_DEBUG,			// device flags
	DBG_REG | DBG_CMD | DBG_CPU | DBG_MEM | DBG_IO | DBG_INST | DBG_TRAP,			// debug control flags
	cpu_deb,			// pointer to array of DEBTAB structures
	NULL,			// address of memory size change routine
	NULL,			// pointer to logical name string
	NULL,			// address of help routine
	NULL,			// address of displaying help
	NULL,			// Context available to help routines 
	NULL,			// Device Description 
	
	cpu_breakpoints,	// Breakpoint types supported by the device
	NULL,			// Device type encoded in the flags field
//	0			// Device unit test routine
	};

/* Clock data structures

   rtc_dev      RTC device descriptor
   rtc_unit     RTC unit
   rtc_reg      RTC register list
*/

UNIT rtc_unit = { UDATA (&rtc_svc, 0, 0), 16000 };

REG rtc_reg[] = {
    { FLDATA (PIE, rtc_pie, 0) },
    { DRDATA (TIME, rtc_unit.wait, 24), REG_NZ + PV_LEFT },
    { DRDATA (TPS, rtc_tps, 8), PV_LEFT + REG_HRO },
    { NULL }
    };

MTAB rtc_mod[] = {
    { MTAB_XTD|MTAB_VDV, 50, NULL, "50HZ",
      &rtc_set_freq, NULL, NULL },
    { MTAB_XTD|MTAB_VDV, 60, NULL, "60HZ",
      &rtc_set_freq, NULL, NULL },
    { MTAB_XTD|MTAB_VDV, 0, "FREQUENCY", NULL,
      NULL, &rtc_show_freq, NULL },
    { 0 }
    };

DEVICE rtc_dev = {
    "RTC", &rtc_unit, rtc_reg, rtc_mod,
    1, 8, 8, 1, 8, 8,
    NULL, NULL, &rtc_reset,
    NULL, NULL, NULL
    };

/* ========== Suspension System (Section II-8.2) ========== */
// The suspension system is able to interrupt the current micro-program at the end of every micro-instruction, and to launch a special micro-program. 
// The suspension request is either issued by a peripheral or internal to the CPU.
// On occurence of a suspension, the CPU status, i.e. the contents of U, J, T registers and of B, Tz, To, Ao indicators are transferred in a 
// The suspension micro-program is then executed.
// At the end of the suspension program, the initial context is restored from the values previously saved in the stack.
uint16 susp_req;		// suspension requests
uint16 susp_lvl;		// suspension trap level
uint32 susp_reqhi = 0; 		// Highest suspension request

int susp_stack_ptr = 0;

/* De-activation Word Table (DVT) - Section III-5 */
uint16 dvt_table[32];         /* 32 de-activation words */
t_addr cpt_base = 0;          /* Context Pointer Table base (M[10]) */

// Traps
// The origin of a trap is an abnormal condition detected at the end of a micro-instruction.
// The trap processing microcode:
// - protects bytes 4 to 9 of the memory which contain L- and P-register values and the indicators status of the context of the instruction which initiated the trap;
// - signals the cause of the trap by settinga bit in memory word 2;
// - performs a call to supervisor section 0.
uint16 trp_req;			// trap requests
uint16 trp_lvl;			// current trap level
uint32 trp_reqhi = 0; 		// Highest trap request

/* ========== SIMH Interface Functions ========== */
t_stat sim_instr(void) {
    uint16 inst, save_P;
    t_stat reason = 0;

    while (reason == 0) {
    	// // sim_printf("\ncpu_state.reg_P: %#05x\n", cpu_state.reg_P);
        if (cpu_astop) {
            cpu_astop = 0;
            return SCPE_STOP;
        }
        if (sim_interval <= 0) {
            if ((reason = sim_process_event()))
                break;
        }
        
        sim_interval--;

        /* Check for traps.
         * Traps that became pending asynchronously (e.g. a future watchdog)
	 * between the previous instruction's completion and this fetch.
	 * Traps raised synchronously by instruction execution itself are
	 * already dispatched from inside one_inst(); this exists only for
	 * sources not tied to a specific instruction. */
	if (cpu_state.trap_pending) {
	    int cause = mitra_resolve_trap_cause(cpu_state.trp_req_bits);
	    if (cause >= 0) {
		cpu_state.trap_cause = cause;
		reason = mitra_trap(cause, cpu_state.reg_P);
		if (reason != SCPE_OK)
		    break;
		continue;   /* re-check breakpoints/suspensions/interrupts before fetching */
	    }
	    cpu_state.trap_pending = FALSE;  /* defensive: clear spurious flag */
	}
        /* 
         * Check for suspensions
         * Suspensions are called interrupts in modern parlance as they are unconditionaly processed at the end of the current instruction.
         * In contrast Mitra's interrupts are managed by the code, not the hardware. 
         * The manual (section II-8.2) describes a hardware suspension system distinct from interrupts, operating at the micro-program level with a 4-deep stack.
         * Suspensions are used to couple peripherals requiring "urgent or frequent transfers" with 300 μs maximum response time. 
        */
        mitra_suspension_process();
        
        /* 
        * Check for interrupts FIXME
        *
        * This is incorrect, not all instructions are interruptable
        */
        cpu_state.int_reqhi = get_highest_interrupt();
        
        // // sim_printf("cpu_state.MA = %#05x, cpu_state.int_reqhi = %#05x, curr_int_lvl = %#05x", cpu_state.MA, cpu_state.int_reqhi, cpu_state.reg_8);
                
        if ((cpu_state.MA == 0) && (cpu_state.int_reqhi >= 0) && (cpu_state.int_reqhi > (cpu_state.reg_8 / 2))) {
            uint16 pa;
	    reason = cpt_lookup((uint16)cpu_state.int_reqhi, &pa);
	    if (reason != SCPE_OK) {
	    	// sim_printf("reason != SCPE_OK.  reason = %#05x, cpu_state.int_reqhi = %#05x, pa = %#05x", reason, cpu_state.int_reqhi, pa);
	        break;
	        }
            /* Accept interrupt
             * Save context of currently-running level (per DIT manual section)
             * CPT is a 32-word table at absolute address M[10].
             * CPT[i] = word address of the context save area for level i.
             * Save area layout: word 0=Indicators, 1=X, 2=E, 3=A, 4=G, 5=L, 6=P 
             */
            reason = mitra_interrupt_accept(cpu_state.int_reqhi, high_speed);
            if (reason != SCPE_OK) break;
            
        } else {
            /* Normal instruction fetch */
            /* Mode-qualified execute breakpoint: unqualified 'E' always matches;
	     * 'M' matches in master mode (MS=1), 'U' in slave/user mode (MS=0) 
	     */
	    if (sim_brk_summ) {
		    uint32 btyp = SWMASK('E') | (cpu_state.MS ? SWMASK('M') : SWMASK('U'));
		    uint32 hit = sim_brk_test(cpu_state.reg_P, btyp);
		    if (hit) {
			if (hit & SWMASK('M'))
			    reason = STOP_MBKPT;
			else if (hit & SWMASK('U'))
			    reason = STOP_UBKPT;
			else
			    reason = STOP_IBKPT;
			sim_interval++;
			break;
		    }
		}
		
            // Normal case, instruction execution 
            cpu_state.trap_P = save_P = cpu_state.reg_P;
            inst = read_word(cpu_state.reg_P);
            cpu_state.reg_P = (cpu_state.reg_P + 2);
            if (inst != 0) {
                // // sim_printf("\n--- sim_instr: fetched inst=%#010x at P=%#010x ---\n", inst, save_P);
                is_loop_P(inst, cpu_state.reg_P);
                
                // Print the instruction  mnemonic
                // fprint_sym(stdout, save_P, (unsigned int *) &inst, NULL, 0);
                // // sim_printf("\n");
                
                reason = one_inst(inst, save_P, cpu_state.cpu_mode, & cpu_state.trap_P);
                // // sim_printf("\n--- sim_instr: one_inst() returned reason=%#04x ---", reason);
                if (reason > 0 && reason != STOP_HALT) {
                    // // sim_printf("\n    P restored to %#010x (was advanced to %#010x) due to reason=%#010x",
                    //          save_P, cpu_state.reg_P, reason);
                    cpu_state.reg_P = save_P;
                }
                if (reason == STOP_IONRDY)
                    reason = 0;
            }
        }
    }
    if (pcq_r)
        pcq_r->qptr = pcq_p;
    return reason;
}

void is_loop_P(uint16 inst, uint16 PC) {
	// static uint16 PChistpoint = 0;
	// static void PChistory[16];
	int i = 0;
	for(; i < 16; i++) {
		if((PChistory[i] == PC)) {
			break;
			}
		}
	if(i == 16) {
		// // sim_printf("\n--- sim_instr: fetched inst=%#010x at P=%#010x ---\n", inst, PC);
	}
	PChistory[PChistpoint] = PC;
	PChistpoint++;
	if(PChistpoint > 15) {
		PChistpoint = 0;
		}
}

/* Helper to get highest pending interrupt */
int get_highest_interrupt(void) {
    int int_level;
    if (cpu_state.MA == false) {
    	// Interrupts are unmasked
	for (int_level = 31; int_level >= 0; int_level--) {
		/* 
		* intrpt_pending is a 32-bit bit map of pending interrupts, set by devices, cleared when the interrupt is taken
		* This is better than having a 'cpu_state.int_level' because it lower level interrupts of enables devices to be 
		* remembered after a higher level interrupt has been processed
		*/
		// sim_printf("[get_highest_interrupt]  int level=%d, cpu_state.intrpt_pending=%#09x, 1u << int_level=%#09x\n", int_level, cpu_state.intrpt_pending, (0x01 << int_level));
		if(cpu_state.intrpt_pending & (0x01 << int_level)) {
		    sim_printf("[get_highest_interrupt] priority scan: found int level=%d, cpu_state.intrpt_pending=%#05x\n", int_level, cpu_state.intrpt_pending);
		    return int_level;
		    }
	    }
    }
    return -1;   /* nothing pending */
}

/* ========== Memory Access Functions ========== */
// The address is given for bytes, even if memory is a 16 bits array
// And it's forbidden to write a word at a odd address
// read_word() returns a 16bits word
t_value read_word(t_addr va) {
    if (va & 1) { // Addresses should be even
        // sim_printf("\n[read_word()] va=%#05x ** ODD ADDRESS ** -> TRAP_AI queued",  va);
        cpu_state.trp_req_bits |= (1u << TRAP_AI);
        cpu_state.trap_pending = TRUE;
        exit(-1);
    }
    uint16 pa1 = VA_TO_PA(va); // Prepare the code for Mitra-125, 225, etc that have virtual memory
    uint16 pa = pa1  >> 1;	// The address is given for bytes, but M[] is a 16 bits array
    if (pa >= MEMsize) {
        /* Trigger address invalid trap (TRAP_AI) */
        // sim_printf("\n    [MEM] trap in read_word  va=%#010x pa=%#010x  ** OUT OF RANGE ** (MAX_MEM_WORDS=%d) -> TRAP_AI queued",
        //         va, pa, MAX_MEM_WORDS);
        cpu_state.trp_req_bits |= (1 << TRAP_AI);
        cpu_state.trap_pending = TRUE;
        exit(-1);
    }
    // // sim_printf("\n[MEM] read_word  pa=%#05x, value: %#05x, sizeof value: %#05x\n", pa, M[pa], sizeof(M[pa]));
    return M[pa];
}

// The address is given for bytes, even if memory is a 16 bits array
// And it's forbidden to write a word at a odd address
void write_word(t_addr va, t_value val) {
    if (va & 1) {
        // sim_printf("\n[write_word()] va=%#05x ** ODD ADDRESS ** -> TRAP_AI queued",  va);
        cpu_state.trp_req_bits |= (1u << TRAP_AI);
        cpu_state.trap_pending = TRUE;
        exit(-1);
    }
    uint16 pa1 = VA_TO_PA(va);
    uint16 pa = pa1  >> 1;	// The address is given for bytes, but M[] is a 16 bits array
// sim_printf("\n    Entering write_word()  va=%#010x pa=%d val=%#010x", va, pa, val);
    if (pa >= MEMsize) {
        // sim_printf("\n    [MEM] write_word va=%#010x pa=%d val=%#010x ** OUT OF RANGE ** (MAX_MEM_WORDS=%d) -> TRAP_AI queued",
        //         va, pa, val, MAX_MEM_WORDS);
        cpu_state.trp_req_bits |= (1 << TRAP_AI);
        cpu_state.trap_pending = TRUE;
        exit(-1);
    }
    /* Check memory protection */
    if (!cpu_state.PR && MP[pa]) {  /* Protection bit set and cpu_state.PR=0 */
        // sim_printf("\n    [MEM] write_word va=%#010x pa=%#010x val=%#010x ** PROTECTED ** (cpu_state.PR=0, prot bit set) -> TRAP_PM queued",
        //         va, pa, val);
        cpu_state.trp_req_bits |= (1 << TRAP_PM);
        cpu_state.trap_pending = TRUE;
        return;
    }
    // sim_printf("\n[MEM] write_word pa=%#010x val=%#010x (was %#010x)\n", pa, val, M[pa]);
    M[pa] = val;
}

uint8 read_byte(t_addr va) {
    // The address is given for bytes, but M[] is a 16 bits array
    uint16 pa1 = VA_TO_PA(va);
    uint16 word_addr = pa1 & 0xFFFE;	// The address is given for bytes, but M[] is a 16 bits array
    uint16 word = read_word(word_addr);
    uint8 byte = 0;

    if (va & 1) {
	// Odd means the left byte, so shift to left and we erase the right byte
	byte = (word >> 8) & 0x00FF;
	}
    else {
    	// Even means the right byte, so we erase the left byte
	byte = word & 0x00FF;
    	}

    // sim_printf("\n    [MEM] read_byte  va=%#010x (word %#010x, %#010x byte) -> %#010x",
    //         va, word_addr, (va & 1) ? "low" : "high", byte);
    return byte;
}

void write_byte(t_addr va, uint8 val) {
    // The address is given for bytes, but M[] is a 16 bits array
    uint16 pa1 = VA_TO_PA(va);
    uint16 word_addr = pa1 & 0xFFFE;	// The address is given for bytes, but M[] is a 16 bits array
    uint16 word = read_word(word_addr);
    uint16 wordReass;
    if (va & 1) {
        // Odd means the left byte
        wordReass = (word & 0x00FF) | ((val << 8) & 0xFF00); // we erase the left byte before writing it
        }
    else {
	// Even means the right byte
        wordReass = (word & 0xFF00) | (val & 0x0FF);
        }
    // sim_printf("\n    [MEM] write_byte va=%#010x (word %#010x, %#010x byte) val=%#010x",
    //         va, word_addr, (va & 1) ? "right byte" : "left byte", val);
    write_word(word_addr, wordReass);
}

/* ========== CPU Reset and Management ========== */
t_stat cpu_reset(DEVICE * dptr) {
    cpu_state.reg_A = cpu_state.reg_E = cpu_state.reg_X = cpu_state.reg_L = cpu_state.reg_G = cpu_state.reg_P = cpu_state.S = 0;
    cpu_state.MREG = cpu_state.reg_V = cpu_state.reg_W = cpu_state.U = 0;
    cpu_state.C = cpu_state.OV = cpu_state.MS = 0;
    cpu_state.MS = 1; // We boot in master mode
    cpu_state.MA = cpu_state.PR = 0;
    cpu_state.cpu_mode = 0;
    cpu_state.reg_8 = 0; // 2 * interrupt level
    cpu_state.susp_req_bits = 0;
    susp_stack_ptr = 0;
    cpu_state.SuspensionStack[susp_stack_ptr].J_reg = 0;
    cpu_state.trp_req_bits = 0;
    cpu_state.trap_pending = FALSE;
    cpu_state.cpu_running = 0;
    cpu_state.panel_addr_lights = 0;
    cpu_state.panel_data_lights = 0;
    panel_reset();
    if (io_init())              /* build dio_disp[] so devices are usable */
        return SCPE_IERR;
//    uint16 ctx_table = M[10]; // FIXME how to assign an address in Mitra's simulated space to ctx_table?
    /* At cpu_reset(), the simulator does not need to initialize its own CPT in memory. 
    Every interrupt has an associated pointer indicating a memory area in which the context may be saved on occurence of an interrupt at this level. 
    The memory area for saving the context at a given level is actually reserved only if a program is connected to this level. 
    Generally, this area is located immediately after the program storage area.
    This area contains the register and indicator values at the last interrupt time (either if a higher level interrupt has been accepted, or if the level has been de-activated). 
    If the program is never interrupted, the saving area contains the initial program contents (at the time its execution is started).
    For example, it could allocate 32 context areas (7 words each) and fill the CPT at M[10] with their addresses. 
    This would allow the interrupt system to be tested independently of a full OS.
    */
    
    sim_brk_types = SWMASK('E') |  SWMASK('M') | SWMASK('U') | /* we support execution breakpoints with parameters */
              SWMASK('R') | SWMASK('W');  
    sim_brk_dflt  = SWMASK('E');   /* default type for BREAK */

    return SCPE_OK;
}

/* Memory examine */
t_stat cpu_ex (t_value *vptr, t_addr addr, UNIT *uptr, int32 sw)
{
    uint16 pa = addr >> 1;	// The address is given for bytes, but M[] is a 16 bits array

	if (pa > MAX_MEM_WORDS)
	    return SCPE_REL;
	if (pa >= MEMsize)
	    return SCPE_NXM;
	if (vptr != NULL) {
	    *vptr = M[pa];
	    }
	// sim_printf("\nAddress at: %#05x contains: %#05x\n", addr, M[pa]);
	return SCPE_OK;
}

/* Memory deposit */
t_stat cpu_dep(t_value val, t_addr addr, UNIT * uptr, int32 sw) {
    uint16 pa = addr >> 1;	// The address is given for bytes, but M[] is a 16 bits array

    // sim_printf("\nDeposit: %#05x to: %#05x\n", val, addr);
    if (pa >= MEMsize)
        return SCPE_NXM;
    M[pa] = val;
    // sim_printf("\nMemory now contains: %#05x\n", M[pa]);
    return SCPE_OK;
}

/* Set memory size */
t_stat cpu_set_size(UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
    uint16 i;
    uint16 old_size;

    old_size = MEMsize;

    /* Validate requested memory size is a multiple of 4096 as Mitra memory comes in 4K increments */
    if (val <= 0 || val > MAX_MEM_WORDS || (val % 4096) != 0)
        return SCPE_ARG;

    /* Check whether memory to be removed contains data */
    if (val < old_size) {
        for (i = val; i < old_size; i++) {
            if (M[i] != 0) {
                if (!get_yn("Really truncate memory [N]?", FALSE))
                    return SCPE_OK;
                break;
            }
        }
    }

    /* Clear memory that is being removed */
    if (val < old_size) {
        for (i = val; i < MAX_MEM_WORDS; i++)
            {
            M[i] = 0;
            MP[i] = FALSE;
            }
    }

    /* Initialize newly enabled memory */
    else if (val > old_size) {
        for (i = old_size; i < val; i++)
            {
            M[i] = 0;
            MP[i] = FALSE;
            }
    }

    /* Update available memory */
    MEMsize = val;
    uptr->capac = val * 2;          /* amount of bytes, not words <-- SCP's SHOW / SAVE / RESTORE use this */
    
    return SCPE_OK;
}

/* The real time clock runs continuously; therefore, it only has
   a unit service routine and a reset routine.  The service routine
   sets an interrupt that invokes the clock counter.  The clock counter
   is a "one instruction interrupt", and only MIN/SKR are valid.


t_stat rtc_svc (UNIT *uptr)
{
if (rtc_pie)                                            /* set pulse intr *
    int_req = int_req | INT_RTCP;
rtc_unit.wait = sim_rtcn_calb (rtc_tps, TMR_RTC);       /* calibrate *
sim_activate (&rtc_unit, rtc_unit.wait);                /* reactivate *
return SCPE_OK;
} */

/* Clock interrupt instruction */

t_stat rtc_inst (uint32 inst)
{
return SCPE_OK;
}

/* Clock reset */

t_stat rtc_reset (DEVICE *dptr)
{
rtc_pie = 0;                                            /* disable pulse */
rtc_unit.wait = sim_rtcn_init (rtc_unit.wait, TMR_RTC); /* initialize clock calibration */
sim_activate (&rtc_unit, rtc_unit.wait);                /* activate unit */
return SCPE_OK;
}

/* Set frequency */

t_stat rtc_set_freq (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
if (cptr)
    return SCPE_ARG;
if ((val != 50) && (val != 60))
    return SCPE_IERR;
rtc_tps = val;
return SCPE_OK;
}

/* Show frequency */

t_stat rtc_show_freq (FILE *st, UNIT *uptr, int32 val, CONST void *desc)
{
fprintf (st, (rtc_tps == 50)? "50Hz": "60Hz");
return SCPE_OK;
}

/* ========== History Functions ========== */
void inst_hist(uint32 c, uint32 pc, uint32 tp) {
    if (cpu_state.cpu_mode == hst_exclude)
        return;
    hst_p = (hst_p + 1);
    if (hst_p >= hst_lnt)
        hst_p = 0;
    hst[hst_p].typ = tp | (cpu_state.OV << 4) | (cpu_state.cpu_mode << 5);
    hst[hst_p].P = pc;
    hst[hst_p].A = cpu_state.reg_A;
    hst[hst_p].E = cpu_state.reg_E;
    hst[hst_p].X = cpu_state.reg_X;
    hst[hst_p].L = cpu_state.reg_L;
    hst[hst_p].G = cpu_state.reg_G;
    hst[hst_p].S = cpu_state.S;
    hst[hst_p].U = cpu_state.U;
    hst[hst_p].V = cpu_state.reg_V;
    hst[hst_p].W = cpu_state.reg_W;
    hst[hst_p].MREG = cpu_state.MREG;
    hst[hst_p].ea = HIST_NOEA;
}

/*
* CPU modes
- MC1 : executes the basic instruction set and the coupling functions for peripherals which are connectable to CPU's Minibus only.
- MC2 : includes the optional instruction set and the coupling functions for peripherals which are connectable to the Minibus of either the CPU or an lOP.
- MC3 : executes the coupling for peripherals which are connectable to an lOP's Minibus.
*/
t_stat cpu_set_type(UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
    if (cptr != NULL)                   /* no argument expected */
        return SCPE_ARG;
    if (val < MODE_MC1 || val > MODE_MC3)
        return SCPE_ARG;

    cpu_state.cpu_mode = (uint8)val;

    /* Only MC1 is currently implemented. Warn the operator
     * instead of silently pretending MC2/MC3 work. */
    if (val != MODE_MC1)
        sim_printf("\nCPU: MC%d selected, but only MC1 instruction set is implemented.\n",
                   val + 1);
    return SCPE_OK;
}

t_stat cpu_set_fp(UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
    if (cptr != NULL)
        return SCPE_ARG;
    if (val)
        uptr->flags |= UNIT_FP;
    else
        uptr->flags &= ~UNIT_FP;

    if (uptr->flags & UNIT_FP)
        sim_printf("\nCPU: floating point enabled.\n");
    else
        sim_printf("\nCPU: floating point disabled.\n");
    return SCPE_OK;
}

/* Set history */
t_stat cpu_set_hist (UNIT *uptr, int32 val, CONST char *cptr, void *desc)
{
int32 i, lnt;
t_stat r;

if (cptr == NULL) {
    for (i = 0; i < hst_lnt; i++)
        hst[i].typ = 0;
    hst_p = 0;
    return SCPE_OK;
    }
lnt = (int32) get_uint (cptr, 10, HIST_MAX, &r);
if ((r != SCPE_OK) || (lnt && (lnt < HIST_MIN)))
    return SCPE_ARG;
hst_p = 0;
if (sim_switches & SWMASK('S'))
    hst_exclude = MODE_MC1;
else if (sim_switches & SWMASK('L'))
    hst_exclude = MODE_MC2;
else if (sim_switches & SWMASK('X'))
    hst_exclude = MODE_MC3;
else
    hst_exclude = MODE_EXCL;
if (hst_lnt) {
    free (hst);
    hst_lnt = 0;
    hst = NULL;
    }
if (lnt) {
    hst = (InstHistory *) calloc (lnt, sizeof (InstHistory));
    if (hst == NULL)
        return SCPE_MEM;
    hst_lnt = lnt;
    }
return SCPE_OK;
}

/* Show history */

t_stat cpu_show_hist(FILE * st, UNIT * uptr, int32 val, CONST void * desc) {
    int32 k, lnt;
    CONST char * cptr = (CONST char * ) desc;
    t_stat r;
    InstHistory * h;
    static
    const char * cyc[] = {
        "   ",
        "   ",
        "INT",
        "TRP"
    };
    static
    const char * modes = "NMU?";
    if (hst_lnt == 0)
        return SCPE_NOFNC;
    if (cptr) {
        lnt = (int32) get_uint(cptr, 10, hst_lnt, & r);
        if (r != SCPE_OK || lnt == 0)
            return SCPE_ARG;
    } else {
        lnt = hst_lnt;
    }
    fprintf(st, "CYC PC    MD OV A        E        X        EA\n\n");
    uint16 hst_p_loc = hst_p;
    for (k = 0; k < lnt; k++) {
        h = & hst[(++hst_p_loc) % hst_lnt];
        if (h->typ) {
            fprintf(st, "%s %d %c  %o  %d %d %d\n",
                cyc[h->typ & 3], h->P, modes[(h->typ >> 5) & 3],
                (h->typ >> 4) & 1, h->A, h->E, h->X);
        }
    }
    return SCPE_OK;
}

t_stat cpu_show_size(FILE *st, UNIT *uptr,
                     int32 val, CONST void *desc)
{
    fprintf(st, "Memory size: %uK words", MEMsize / 1024);
    return SCPE_OK;
}
