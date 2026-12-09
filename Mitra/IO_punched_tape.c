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
/* 
1. TAPE READER:

WD Advance reading with leader detection: 
	register A: 1 
	register E:8

WD Play advances without leader detection 
	register A: 3 
	register E:8

Stop 
	register A:2 
	register E:8

Status reading RD 
	register E:8 
	result in A 

        0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15
      +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
      | err |                 |     caractère lu      |
      +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+

err: 
	00: no error 
	10: 
		power off 
		manual 
		absence of paper 
		paper break 
		(this list is exhaustive) 
	11: stops

---------------------------------------------------------
2. TAPE PUNCHER:

WD dialogues with the Program 

         0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15
       +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
 A     | S|                    |        données        |
       +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+

S: 
	0 Stop. 
	1 Advance 

E 18

Status reading RD 
	register E: 18 
	result in A 

        0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15
      +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
      | err |                not used                 |
      +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+

RD
	Result in A

err: 
	00 No error. 
	10 Error. 
	11 Stop.

Error: 
	Power off. 
	No paper. 
	the operator feeds paper simultaneously. 
	(exhaustive list)

Reader WD (E=8):
   A = 1 -> advance with leader detection
   A = 3 -> advance without leader detection
   A = 2 -> stop

Reader RD (E=8):
   Returns status in A:
     bits 0-1: err (00=no error, 10=offline/no tape/break, 11=stop)
     bits 8-15: last character read

Punch WD (E=18):
   A bit 15 (S): 0=stop, 1=advance
   A bits 0-7: data to punch

Punch RD (E=18):
   Returns status in A:
     bits 0-1: err (00=no error, 10=error, 11=stop)
     
All devices will follow the same integration pattern, they provide:
	 _wd and _rd handlers, 
	 a _poll function for asynchronous transfers, 
	 interrupt generation via int_req, 
	 and use the memory access helpers (read_byte_io, write_byte_io, read_word, write_word). 
	 The device state is stored in static structures, 
	 and attach/detach functions are provided for file‑based devices.
*/

/*
 * PAPER TAPE READER (PTR) AND PUNCH (PTP) – MITRA-15
 *
 * PTR WD (E=8):
 *   A = 1  – advance with leader detection
 *   A = 3  – advance without leader detection
 *   A = 2  – stop
 *
 * PTR RD (E=8):
 *   bits 0-1: err (00=no error, 10=offline/no tape/break, 11=stop)
 *   bits 8-15: last character read
 *
 * PTP WD (E=18):
 *   bit 15 (S): 0=stop, 1=advance
 *   bits 0-7: data to punch
 *
 * PTP RD (E=18):
 *   bits 0-1: err (00=ok, 10=error, 11=stop)
 *
 * Punch tape writer interrupt number is 13
 * Punch tape reader interrupt number is 14
 */

#include "mitra_defs.h"
#include "mitra_cpu.h"
#include "mitra_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>

#define PTR_BOOT_LOAD_ADDR    0        /* memory address the tape loads at   */
#define PTR_BOOT_ENTRY_ADDR   0        /* PC value after a successful load   */
#define PTR_LEADER_BYTE       0x00     /* blank/leader frame to skip over    */
#define PTR_BOOT_MAX_BYTES    4096     /* safety cap on how much we'll load  */

/* Memory Access Functions (defined in mitra_cpu.h) */
extern t_value read_word(t_addr va);
extern void write_word(t_addr va, t_value val);
extern uint8 read_byte(t_addr va);
extern void write_byte(t_addr va, uint8 val);

t_stat ptr_rd(uint16 e_reg, uint16 *val);
t_stat ptr_wd(uint16 e_reg, uint16 result);
t_stat ptp_rd(uint16 e_reg, uint16 *val);
t_stat ptp_wd(uint16 e_reg, uint16 result);

extern DEVICE cpu_dev;

/* ----- Reader state ----- */
typedef struct {
    FILE *image;
    uint32 pos;
    uint32 nzc;          /* non‑zero character seen (leader detection) */
    uint8  last_char;
    uint16 status;
    int    active;
    uint32 mem_addr;
    uint32 bytes_left;
    int    zio;
    int    mode;         /* 1=with leader, 3=without leader */
} PTR_DEV;

/* ----- Punch state ----- */
typedef struct {
    FILE *image;
    uint32 pos;
    uint16 status;
    int    active;
    uint32 mem_addr;
    uint32 bytes_left;
    int    zio;
    int    advance;      /* 0=stop, 1=advance */
} PTP_DEV;

static PTR_DEV ptr = {0};
static PTP_DEV ptp = {0};

/* ----- Reader functions ----- */
t_stat ptr_attach(UNIT *unit, const char *filename)
{
    if (ptr.image) 
    	fclose(ptr.image);
    	
    t_stat r;
    char *saved_filename = unit->filename;

    /* Let the standard SIMH helper open the file and set UNIT_ATT,
       fileref, filename, etc. */
    unit->filename = NULL;
    r = attach_unit(unit, filename);
    if (r != SCPE_OK) {
        unit->filename = saved_filename;
        return r;
    }

    ptr.pos = 0;
    ptr.nzc = 0;
    ptr.last_char = 0;
    ptr.status = 0;
    return SCPE_OK;
}

t_stat ptr_detach(UNIT *unit)
{
    ptr.image = NULL;
    ptr.active = 0;
    detach_unit(unit);
    return SCPE_OK;
}

static void ptr_interrupt(void)
{
    uint32 int_req = (1 << 5);   /* typical interrupt level for reader */
    io_interrupt_dispatch(int_req, false);
}

/*
* A wrapper function to manage RD or WD instruction execution
* - matching dio_handler_t: t_stat xxx_dio(uint16 inst, t_bool is_write),
* - that reads cpu_state.reg_E/reg_A and 
* - calls the device's own _wd/_rd function, writing results back into cpu_state.reg_A for RD.
*/
t_stat ptr_dio_handler(uint16 inst, t_bool is_write) {
    switch(cpu_state.reg_E) {
    	case 0x08:
	    if(is_write) {
		return ptr_wd(cpu_state.reg_E, cpu_state.reg_A);
		}
	    else {
		 return ptr_rd(cpu_state.reg_E, &cpu_state.reg_A);
		 }
	    break;
    
    	case 0x18:
	    if(is_write) {
		return ptp_wd(cpu_state.reg_E, cpu_state.reg_A);
		}
	    else {
		 return ptp_rd(cpu_state.reg_E, &cpu_state.reg_A);
		 }
	    break;
	
	default:
	    return SCPE_IOERR;
    }
}

t_stat ptr_wd(uint16 e_reg, uint16 a_val)
{
    if (e_reg != 8) 
    	return SCPE_IOERR;
    uint16 cmd = a_val & 0xFF;
    /* case 1: Advance with leader detection
    /* case 3: Advance without leader detection */
    if (cmd == 1 || cmd == 3) {
        if (!ptr.image) return SCPE_UNATT;
        if (ptr.active) return SCPE_OK;   /* busy */
        ptr.mode = cmd;
        ptr.active = 1;
        ptr.nzc = 0;  /* Reset leader detection */

        /* Channel registers: ADM at &1C, CM at &1D */
        uint16 adm = read_word(0x1C);
        uint16 cm  = read_word(0x1D);
        ptr.mem_addr = adm + 2;
        ptr.bytes_left = cm * 2;
        ptr.zio = 0;
    } else if (cmd == 2) { /* Stop */
        ptr.active = 0;
        ptr.status = 0x03;   /* stop */
    }
    return SCPE_OK;
}

dib_t ptr_dib = {
    0,                  // dva (not used for RD/WD, or set to a dummy channel/dev)
    NULL,               // disp (not used for RD/WD)
    0x61,               // dio: The "Mode" this device claims
    ptr_dio_handler     // dio_disp: The handler function
};

dib_t ptp_dib = {
    0,                  // dva (not used for RD/WD, or set to a dummy channel/dev)
    NULL,               // disp (not used for RD/WD)
    0x62,               // dio: The "Mode" this device claims
    ptr_dio_handler     // dio_disp: The handler function
};

t_stat ptr_rd(uint16 e_reg, uint16 *result)
{
    if (e_reg != 8) 
    	return SCPE_IOERR;
    
    /*
        0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15
      +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
      | err |                 |     caractère lu      |
      +--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+--+
    */

    *result = ((ptr.status & 0x03) << 13) | (ptr.last_char && 0x0FF);
    ptr.status = 0;
    return SCPE_OK;
}

/* ----- Punch functions ----- */
t_stat ptp_attach(UNIT *unit, const char *filename)
{
    t_stat r;
    char *saved_filename = unit->filename;

    if (ptp.image) 
    	fclose(ptp.image);

    /* Let the standard SIMH helper open the file and set UNIT_ATT,
       fileref, filename, etc. */
    unit->filename = NULL;
    r = attach_unit(unit, filename);
    if (r != SCPE_OK) {
        unit->filename = saved_filename;
        return r;
    }

    ptp.pos = 0;
    ptp.status = 0;
    return SCPE_OK;
}

t_stat ptp_detach(UNIT *unit)
{
    ptp.image = NULL;
    ptp.active = 0;
    detach_unit(unit);
    return SCPE_OK;
}

static void ptp_interrupt(void)
{
    uint32 int_req = (1 << 6);   /* typical interrupt level for punch */
    io_interrupt_dispatch(int_req, false);
}

t_stat ptp_wd(uint16 e_reg, uint16 a_val)
{
    if (e_reg != 18) return SCPE_IOERR;
    if (!ptp.image) return SCPE_UNATT;
    
    ptp.advance = (a_val >> 15) & 1;  /* Bit 15 = S flag */
    if (ptp.advance) {
        if (ptp.active) return SCPE_OK;
        ptp.active = 1;
        uint16 adm = read_word(0x1C);
        uint16 cm  = read_word(0x1D);
        ptp.mem_addr = adm + 2;
        ptp.bytes_left = cm * 2;
        ptp.zio = 0;
        ptp.status = 0;   /* Clear status on start */
    } else {
        ptp.active = 0;
        ptp.status = 0x03;   /* stop */
    }
    return SCPE_OK;
}

t_stat ptp_rd(uint16 e_reg, uint16 *result)
{
    if (e_reg != 18) return SCPE_IOERR;
    *result = ptp.status & 0x03;
    ptp.status = 0;
    return SCPE_OK;
}

/* Reset functions */
void ptr_reset(DEVICE *dptr) { ptr.active = 0; ptr.status = 0; }
void ptp_reset(void) { ptp.active = 0; ptp.status = 0; }

/* ========== SIMH STRUCTURES ========== */

/* PTR service routine */
t_stat ptr_svc(UNIT *uptr)
{
    return SCPE_OK;
}

/* PTR device reset routine */
t_stat ptr_reset_dev(DEVICE *dptr)
{
    ptr_reset(dptr);
    return SCPE_OK;
}

/* PTR device boot routine */
t_stat ptr_boot(int32 unit_num, DEVICE *dptr)
{
    UNIT *uptr;
    int32 c;
    uint32 addr;

    if (unit_num != 0)
        return SCPE_NXDEV;              /* Punch tape reader only has one unit */

    uptr = &dptr->units[unit_num];

    if ((uptr->flags & UNIT_ATT) == 0)
        return SCPE_UNATT;              /* no tape image attached */

    if (uptr->fileref == NULL)
        return SCPE_IERR;

    if (fseek(uptr->fileref, 0, SEEK_SET) != 0)
        return SCPE_IOERR;

    /* Skip the leader: real paper tape starts with a run of blank frames
       used to thread the tape through the reader before real data
       begins. */
    while ((c = fgetc(uptr->fileref)) == PTR_LEADER_BYTE)
        ;

    if (c == EOF)
        return SCPE_FMT;                /* tape was empty, or all leader */

    /* Load the rest of the tape verbatim into memory, one byte per
       frame, starting at PTR_BOOT_LOAD_ADDR. The first non-leader
       byte already read above is included as the first loaded byte. */
    addr = PTR_BOOT_LOAD_ADDR;
    write_byte(addr++, (uint8)c);

    while (addr < PTR_BOOT_LOAD_ADDR + PTR_BOOT_MAX_BYTES) {
        c = fgetc(uptr->fileref);
        if (c == EOF)
            break;
        write_byte(addr++, (uint8)c);
    }

    /* Reset the controller and CPU exactly as a hardware reset/boot
       would, then transfer control to the freshly loaded code. */
    ptr_reset(dptr);
    cpu_reset(&cpu_dev);
    cpu_state.MS = 1;                   /* master/privileged mode */
    cpu_state.PR = 0;                   /* no protected-area restriction yet */
    cpu_state.reg_P = PTR_BOOT_ENTRY_ADDR;
    cpu_state.cpu_running = 1;

    return SCPE_OK;
}

UNIT ptr_unit = {
    UDATA (&ptr_svc, UNIT_SEQ+UNIT_ATTABLE+UNIT_ROABLE, 0),
           SERIAL_IN_WAIT
    };

REG ptr_reg[] = {
    { DRDATA("POS", ptr.pos, 18) },
    { DRDATA("LASTCHAR", ptr.last_char, 8) },
    { ORDATA("STATUS", ptr.status, 16) },
    { FLDATA("ACTIVE", ptr.active, 0) },
    { FLDATA("MODE", ptr.mode, 0) },
    { NULL }
    };

/* PTR modifier table */
MTAB ptr_mod[] = {
    { 0 }
    };

DEVICE ptr_dev = {
    "PTR",              /* name */
    &ptr_unit,          /* units */
    ptr_reg,            /* registers */
    ptr_mod,            /* modifiers */
    1,                  /* numunits */
    10,                 /* aradix */
    16,                 /* awidth */
    1,                  /* aincr */
    8,                  /* dradix */
    8,                  /* dwidth */
    NULL,               /* examine */
    NULL,               /* deposit */
    &ptr_reset_dev,     /* reset */
    &ptr_boot,          /* boot */
    &ptr_attach,        /* attach */
    &ptr_detach,        /* detach */
    &ptr_dib,               /* ctxt */
    DEV_DISABLE,        /* flags */
    0,                  /* dctrl */
    NULL,               /* debflags */
    NULL,               /* msize */
    NULL,               /* lname */
    NULL,               /* help */
    NULL,               /* attach_help */
    NULL,               /* help_ctxt */
    NULL,               /* description */
};

/* ===== PTP Structures ===== */

/* PTP service routine */
t_stat ptp_svc(UNIT *uptr)
{
    return SCPE_OK;
}

/* PTP reset routine */
t_stat ptp_reset_dev(DEVICE *dptr)
{
    ptp_reset();
    return SCPE_OK;
}

/* PTP unit definition */
UNIT ptp_unit = {
    UDATA(&ptp_svc, UNIT_SEQ | UNIT_ATTABLE, 0)
};

REG ptp_reg[] = {
    { DRDATA("POS", ptp.pos, 18) },
    { ORDATA("STATUS", ptp.status, 16) },
    { FLDATA("ACTIVE", ptp.active, 0) },
    { FLDATA("ADVANCE", ptp.advance, 0) },
    { NULL }
    };

MTAB ptp_mod[] = {
    { 0 }
    };

DEVICE ptp_dev = {
    "PTP",              /* name */
    &ptp_unit,          /* units */
    ptp_reg,            /* registers */
    ptp_mod,            /* modifiers */
    1,                  /* numunits */
    10,                 /* aradix */
    16,                 /* awidth */
    1,                  /* aincr */
    8,                  /* dradix */
    8,                  /* dwidth */
    NULL,               /* examine */
    NULL,               /* deposit */
    &ptp_reset_dev,     /* reset */
    NULL,               /* boot */
    &ptp_attach,        /* attach */
    &ptp_detach,        /* detach */
    &ptp_dib,               /* ctxt */
    DEV_DISABLE,        /* flags */
    0,                  /* dctrl */
    NULL,               /* debflags */
    NULL,               /* msize */
    NULL,               /* lname */
    NULL,               /* help */
    NULL,               /* attach_help */
    NULL,               /* help_ctxt */
    NULL,               /* description */
 };
