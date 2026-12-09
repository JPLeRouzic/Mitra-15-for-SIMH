/* sds_defs.h: SDS 940 simulator definitions

   Copyright (c) 2001-2020, Robert M. Supnik
 * Copyright (c) 2026, Jean-Pierre Le Rouzic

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

#ifndef SDS_DEFS_H_
#define SDS_DEFS_H_    0

#include "sim_defs.h"                                   /* simulator defns */

/* Simulator stop codes */

#define STOP_IONRDY     1                               /* I/O dev not ready */
#define STOP_HALT       2                               /* HALT */
#define STOP_IBKPT      3                               /* breakpoint */
#define STOP_INVDEV     4                               /* invalid dev */
#define STOP_INVINS     5                               /* invalid instr */
#define STOP_INVIOP     6                               /* invalid I/O op */
#define STOP_INDLIM     7                               /* indirect limit */
#define STOP_EXULIM     8                               /* EXU limit */
#define STOP_MMINT      9                               /* mm in intr */
#define STOP_MMTRP      10                              /* mm in trap */
#define STOP_TRPINS     11                              /* trap inst not BRM or BRU */
#define STOP_RTCINS     12                              /* rtc inst not MIN or SKR */
#define STOP_ILLVEC     13                              /* zero vector */
#define STOP_CCT        14                              /* runaway CCT */
#define STOP_MBKPT      15                              /* monitor-mode breakpoint */
#define STOP_NBKPT      16                              /* normal-mode breakpoint */
#define STOP_UBKPT      17                              /* user-mode breakpoint */
#define STOP_DBKPT      18                              /* step-over (dynamic) breakpoint */

#define DBG_REG  0x01
#define DBG_CMD  0x02
#define DBG_CPU  0x04
#define DBG_MEM  0x08
#define DBG_IO   0x10
#define DBG_INST   0x20
#define DBG_TRAP   0x40

/* Mitra-15 modes */
#define MODE_DEBUG     0
#define MODE_MC1     1		// executes the basic instruction code and the coupling functions for peripherals which are connectable to CPU's Minibus only.
#define MODE_MC2     2		// executes the complementary code and the coupling functions for peripherals on the Minibus of either the CPU or an IOP.
#define MODE_MC3     3		// executes the coupling for peripherals which are connectable to an IOP's Minibus.
#define MODE_EXCL     4		// Mode excluded from history

/* Trap codes */

#define MM_PRVINS       -040                            /* memory protection violation */
#define FP_INVINS       -041                            /* floating point instruction set missing */
#define EXT_INS       -042                            /* missing extented instruction set */
#define MS_PRVINS       -043                            /* master mode violation */

/* Trap types */

#define TRAP_INVINS     0
#define TRAP_PRVINS     1
#define TRAP_NXM        2
#define TRAP_PROT       3
#define TRAP_PARITY     4
#define TRAP_WDOG       5

/* Timers */

#define TMR_RTC         0                               /* clock */
#define TMR_MUX         1                               /* mux */

/*
* The dio_disp table acts as a dynamic patch panel that is rewired every time the system resets. 
* Devices "plug in" their handler functions via their dib_t structures during io_init(), and the CPU routes RD/WD instructions
* to them based on the Mode bits extracted from the instruction's effective address.
*/

/* I/O device definition block */
#define DIO_N_MOD       (128)                 /* FIXME # DIO "modes" at 256? */

typedef struct {
    uint32      dva;                                    /* dev addr (chan+dev) */
    uint32      (*disp)(uint32 op, uint32 dva, uint32 *dvst);
    uint32      dio;                                    /* dev addr (direct IO) */
    t_stat      (*dio_disp)(uint16 inst, t_bool is_write);
    } dib_t;

/* Channel function prototypes
void chan_set_flag (int32 ch, uint32 fl);
void chan_set_ordy (int32 ch);
void chan_disc (int32 ch);
void chan_set_uar (int32 ch, uint32 dev);
t_stat set_chan (UNIT *uptr, int32 val, CONST char *cptr, void *desc);
t_stat show_chan (FILE *st, UNIT *uptr, int32 val, CONST void *desc);
t_stat chan_process (void);
t_bool chan_testact (void);
 */
/* Translation tables */
extern const int8 odd_par[64];


#endif
