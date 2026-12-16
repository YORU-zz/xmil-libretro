/* ---- SASI hard-disk interface ----
	HDD driver layer, TapeOS project.

	原作第128話 X1turbo SASI-IFが根拠、ポート配置は再現側選定（RS-232Cと同型）:
	the novel's ep.128 gives the X1turbo a SASI hard-disk
	interface but no I/O address, so the port assignment
	below is a reproduction-side choice, in the same shape
	as the RS-232C board (usart.c, page 0x0c) and the EMM
	(memio.c, page 0x0d):

	  0x0e00  DATA   (read/write: command, data, status
	                  and message bytes, per phase)
	  0x0e01  STATUS (read)
	          bit0 REQ, bit1 BSY, bit2 C/D (1 = command /
	          status), bit3 I/O (1 = target to initiator),
	          bit4 MSG, bit5 PRESENT (image attached)
	  0x0e02  CTRL   (write)
	          bit0 SEL (1 starts selection),
	          bit1 RST (1 resets the bus to idle)

	The three registers mirror through the lower half of
	page 0x0e (decoded on the low two port bits); the
	upper half keeps the kanji CGROM at 0x0e80-0x0e82,
	which shares this page in the stock core and is
	delegated to unchanged.

	Bus model: idle has BSY = 0. With an image attached,
	writing SEL raises BSY and enters the command phase
	(C/D = 1, I/O = 0, MSG = 0, REQ = 1); the guest writes
	the CDB to DATA. The CDB length follows the opcode's
	top three bits: 0x00-0x1f take 6 bytes, 0x20-0x3f take
	10 bytes, anything else takes 6 bytes and ends in
	CHECK CONDITION. Supported commands, with a fixed
	256-byte sector size:

	  0x00  TEST UNIT READY - straight to status phase
	  0x08  READ(6)  - LBA from CDB bytes 1-3 (byte 1 low
	        5 bits are the top of the LBA), count from
	        byte 4 (0 means 256); data phase C/D = 0,
	        I/O = 1, one byte per DATA read
	  0x0a  WRITE(6) - same LBA/count; data phase
	        C/D = 0, I/O = 0, bytes go straight to the
	        image file and are fflush'ed on completion
	  0x25  READ CAPACITY(10) - 8 data bytes: last LBA
	        and the 256-byte block size, both big-endian
	        32-bit

	An out-of-range LBA/count or an unknown opcode skips
	the data phase and reports status 0x02 (CHECK
	CONDITION). The status phase (C/D = 1, I/O = 1,
	MSG = 0) returns the status byte (0x00 good, 0x02
	CHECK CONDITION) on a DATA read, then the message
	phase (MSG = 1, C/D = 1, I/O = 1) returns 0x00, then
	the bus is idle again. Writing RST returns to idle
	from any phase. This is a synchronous model: REQ is
	always set while BSY is, so a polling guest always
	finds the next byte ready.

	Host image: the environment variable XMIL_HDD_IMAGE
	names the image file, read and written directly
	(capacity = file size / 256 blocks). With it unset
	the device is absent - PRESENT reads 0 and SEL never
	raises BSY - so existing regression suites are
	unaffected. If the named file does not exist and
	XMIL_HDD_CREATE_MB holds an integer megabyte size,
	the image is created zero-filled at that size first.

	The device is deliberately not registered with
	statsave: the image is an external persistent file,
	not machine state, so a save state neither captures
	nor restores it (the same stance as the RS-232C host
	device). */

#include	"compiler.h"
#include	"pccore.h"
#include	"iocore.h"
#include	<stdio.h>
#include	<stdlib.h>
#include	<string.h>

#define	SASI_SECTOR	256

/* status bits */
#define	SASI_ST_REQ	0x01
#define	SASI_ST_BSY	0x02
#define	SASI_ST_CD	0x04
#define	SASI_ST_IO	0x08
#define	SASI_ST_MSG	0x10
#define	SASI_ST_PRESENT	0x20

/* control bits */
#define	SASI_CT_SEL	0x01
#define	SASI_CT_RST	0x02

enum {
	SASI_IDLE = 0,
	SASI_COMMAND,
	SASI_DATA_IN,		/* target to initiator (READ) */
	SASI_DATA_OUT,		/* initiator to target (WRITE) */
	SASI_STATUS,
	SASI_MESSAGE
};

typedef struct {
	UINT8	phase;
	UINT8	cdb[10];
	UINT8	cdbpos;		/* CDB bytes received so far */
	UINT8	cdblen;		/* expected CDB length (0 = unknown) */
	UINT8	status;		/* status byte for the status phase */
	UINT8	cap[8];		/* READ CAPACITY data */
	UINT32	remain;		/* data-phase bytes left */
	UINT32	cappos;		/* READ CAPACITY bytes sent */
	UINT8	fromcap;	/* data phase source is cap[], not file */
} SASI;

static	SASI	sasi;
static	FILE	*sasi_fp = NULL;	/* image, NULL = absent */
static	UINT32	sasi_blocks;		/* capacity in 256-byte blocks */

static void sasi_go_idle(void) {

	if (sasi_fp != NULL) {
		fflush(sasi_fp);
	}
	sasi.phase = SASI_IDLE;
	sasi.cdbpos = 0;
	sasi.cdblen = 0;
	sasi.remain = 0;
	sasi.fromcap = 0;
}

static void sasi_to_status(UINT8 status) {

	sasi.status = status;
	sasi.phase = SASI_STATUS;
	sasi.remain = 0;
	sasi.fromcap = 0;
}

/* Open (or create) the host image named by the environment.
   Any failure leaves the device absent. */
static void sasi_open(void) {

	const char	*path;
	long		size;

	if (sasi_fp != NULL) {
		fclose(sasi_fp);
		sasi_fp = NULL;
	}
	sasi_blocks = 0;
	path = getenv("XMIL_HDD_IMAGE");
	if ((path == NULL) || (path[0] == '\0')) {
		return;
	}
	sasi_fp = fopen(path, "r+b");
	if (sasi_fp == NULL) {
		FILE	*probe;
		const char	*cmb;
		long	mb;

		/* Creation is only for a file that does not
		   exist; an existing but unwritable image is
		   never truncated. */
		probe = fopen(path, "rb");
		if (probe != NULL) {
			fclose(probe);
			return;
		}
		cmb = getenv("XMIL_HDD_CREATE_MB");
		if (cmb == NULL) {
			return;
		}
		mb = strtol(cmb, NULL, 10);
		if (mb <= 0) {
			return;
		}
		sasi_fp = fopen(path, "w+b");
		if (sasi_fp == NULL) {
			return;
		}
		/* zero-fill to mb megabytes (sparse where the
		   host filesystem supports it; reads as zeros
		   either way) */
		if ((fseek(sasi_fp, mb * 1024L * 1024L - 1, SEEK_SET) != 0)
		    || (fputc(0, sasi_fp) == EOF)
		    || (fflush(sasi_fp) != 0)) {
			fclose(sasi_fp);
			sasi_fp = NULL;
			return;
		}
	}
	if (fseek(sasi_fp, 0, SEEK_END) != 0) {
		fclose(sasi_fp);
		sasi_fp = NULL;
		return;
	}
	size = ftell(sasi_fp);
	if (size < 0) {
		fclose(sasi_fp);
		sasi_fp = NULL;
		return;
	}
	sasi_blocks = (UINT32)(size / SASI_SECTOR);
	fseek(sasi_fp, 0, SEEK_SET);
}

void sasi_reset(void) {

	ZeroMemory(&sasi, sizeof(sasi));
	sasi.phase = SASI_IDLE;
	sasi_open();
}

/* A complete CDB has arrived: run it. */
static void sasi_execute(void) {

	UINT32	lba;
	UINT32	count;

	switch (sasi.cdb[0]) {
		case 0x00:			/* TEST UNIT READY */
			sasi_to_status(0x00);
			return;

		case 0x08:			/* READ(6) */
		case 0x0a:			/* WRITE(6) */
			lba = ((UINT32)(sasi.cdb[1] & 0x1f) << 16)
			    | ((UINT32)sasi.cdb[2] << 8)
			    | (UINT32)sasi.cdb[3];
			count = sasi.cdb[4];
			if (count == 0) {
				count = 256;
			}
			if ((lba >= sasi_blocks)
			    || (count > sasi_blocks - lba)) {
				sasi_to_status(0x02);
				return;
			}
			if (fseek(sasi_fp,
				  (long)lba * SASI_SECTOR,
				  SEEK_SET) != 0) {
				sasi_to_status(0x02);
				return;
			}
			sasi.remain = count * SASI_SECTOR;
			sasi.fromcap = 0;
			sasi.phase = (sasi.cdb[0] == 0x08)
					? SASI_DATA_IN : SASI_DATA_OUT;
			return;

		case 0x25:			/* READ CAPACITY(10) */
			if (sasi_blocks == 0) {
				sasi_to_status(0x02);
				return;
			}
			lba = sasi_blocks - 1;	/* last LBA */
			sasi.cap[0] = (UINT8)(lba >> 24);
			sasi.cap[1] = (UINT8)(lba >> 16);
			sasi.cap[2] = (UINT8)(lba >> 8);
			sasi.cap[3] = (UINT8)lba;
			sasi.cap[4] = 0;
			sasi.cap[5] = 0;
			sasi.cap[6] = (UINT8)(SASI_SECTOR >> 8);
			sasi.cap[7] = (UINT8)SASI_SECTOR;
			sasi.cappos = 0;
			sasi.remain = 8;
			sasi.fromcap = 1;
			sasi.phase = SASI_DATA_IN;
			return;

		default:			/* unknown opcode */
			sasi_to_status(0x02);
			return;
	}
}

static void sasi_data_write(REG8 dat) {

	switch (sasi.phase) {
		case SASI_COMMAND:
			if (sasi.cdbpos == 0) {
				/* CDB length from the opcode group */
				switch (dat >> 5) {
					case 0:
						sasi.cdblen = 6;
						break;
					case 1:
						sasi.cdblen = 10;
						break;
					default:
						sasi.cdblen = 6;
						break;
				}
			}
			if (sasi.cdbpos < sizeof(sasi.cdb)) {
				sasi.cdb[sasi.cdbpos] = dat;
			}
			sasi.cdbpos++;
			if (sasi.cdbpos >= sasi.cdblen) {
				sasi_execute();
			}
			break;

		case SASI_DATA_OUT:
			fputc(dat, sasi_fp);
			if (--sasi.remain == 0) {
				fflush(sasi_fp);	/* persist */
				sasi_to_status(0x00);
			}
			break;

		default:
			/* writes outside command/data-out phases
			   are ignored */
			break;
	}
}

static REG8 sasi_data_read(void) {

	REG8	ret;
	int	c;

	switch (sasi.phase) {
		case SASI_DATA_IN:
			if (sasi.fromcap) {
				ret = sasi.cap[sasi.cappos++];
			}
			else {
				c = fgetc(sasi_fp);
				ret = (c == EOF) ? 0 : (REG8)c;
			}
			if (--sasi.remain == 0) {
				sasi_to_status(0x00);
			}
			return(ret);

		case SASI_STATUS:
			ret = sasi.status;
			sasi.phase = SASI_MESSAGE;
			return(ret);

		case SASI_MESSAGE:
			sasi_go_idle();
			return(0x00);

		default:
			return(0xff);
	}
}

static REG8 sasi_status(void) {

	REG8	ret = 0;

	if (sasi_fp != NULL) {
		ret |= SASI_ST_PRESENT;
	}
	switch (sasi.phase) {
		case SASI_COMMAND:
			ret |= SASI_ST_REQ | SASI_ST_BSY | SASI_ST_CD;
			break;
		case SASI_DATA_IN:
			ret |= SASI_ST_REQ | SASI_ST_BSY | SASI_ST_IO;
			break;
		case SASI_DATA_OUT:
			ret |= SASI_ST_REQ | SASI_ST_BSY;
			break;
		case SASI_STATUS:
			ret |= SASI_ST_REQ | SASI_ST_BSY
			     | SASI_ST_CD | SASI_ST_IO;
			break;
		case SASI_MESSAGE:
			ret |= SASI_ST_REQ | SASI_ST_BSY | SASI_ST_CD
			     | SASI_ST_IO | SASI_ST_MSG;
			break;
		default:			/* idle */
			break;
	}
	return(ret);
}

static void sasi_ctrl(REG8 dat) {

	if (dat & SASI_CT_RST) {
		sasi_go_idle();
		return;
	}
	if ((dat & SASI_CT_SEL) && (sasi.phase == SASI_IDLE)
	    && (sasi_fp != NULL)) {
		sasi.phase = SASI_COMMAND;
		sasi.cdbpos = 0;
		sasi.cdblen = 0;
	}
	/* SEL with no image attached never raises BSY */
}

void IOOUTCALL sasi_o(UINT port, REG8 dat) {

	if (port & 0x80) {		/* kanji CGROM shares page 0x0e */
		cgrom_o(port, dat);
		return;
	}
	switch (port & 3) {
		case 0:				/* DATA */
			sasi_data_write(dat);
			break;
		case 2:				/* CTRL */
			sasi_ctrl(dat);
			break;
		default:			/* STATUS is read-only */
			break;
	}
}

REG8 IOINPCALL sasi_i(UINT port) {

	if (port & 0x80) {		/* kanji CGROM shares page 0x0e */
		return(cgrom_i(port));
	}
	switch (port & 3) {
		case 0:				/* DATA */
			return(sasi_data_read());
		case 1:				/* STATUS */
			return(sasi_status());
		default:			/* CTRL is write-only */
			return(0xff);
	}
}
