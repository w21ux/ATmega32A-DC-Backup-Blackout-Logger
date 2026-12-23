#define F_CPU 16000000UL

#include <avr/io.h>
#include <util/delay.h>
#include <stdint.h>
#include "ff.h"
#include "diskio.h"

#define SD_CS_LOW()  (PORTB &= ~(1 << PB4))
#define SD_CS_HIGH() (PORTB |= (1 << PB4))

#define CT_MMC 0x01
#define CT_SD1 0x02
#define CT_SD2 0x04
#define CT_BLK 0x08

static uint8_t CardType = 0;

uint8_t sd_init_stage = 0;
uint8_t sd_init_response = 0xFF;

/* ================= SPI ================= */

static uint8_t SPI_Transfer(uint8_t data)
{
	SPDR = data;

	while (!(SPSR & (1 << SPIF)));

	return SPDR;
}

static void SPI_Pins_Init(void)
{
	DDRB |= (1 << PB4) | (1 << PB5) | (1 << PB7);
	DDRB &= ~(1 << PB6);

	/* Enable internal pull-up on MISO (DO) to avoid floating reads */
	PORTB |= (1 << PB6);
	SD_CS_HIGH();
}

static void SPI_Init_Slow(void)
{
	SPI_Pins_Init();

	SPCR = (1 << SPE) |
	(1 << MSTR) |
	(1 << SPR1) |
	(1 << SPR0);

	SPSR = 0;   /* 125 kHz @ 16 MHz */
}

static void SPI_Init_Fast(void)
{
	SPI_Pins_Init();

	SPCR = (1 << SPE) |
	(1 << MSTR) |
	(1 << SPR0);

	SPSR = 0;   /* 1 MHz @ 16 MHz */
}

/* ================= SD CONTROL ================= */

static uint8_t SD_Wait_Ready(uint16_t timeout_ms)
{
	while (timeout_ms--)
	{
		if (SPI_Transfer(0xFF) == 0xFF)
		return 1;

		_delay_ms(1);
	}

	return 0;
}

static void SD_Deselect(void)
{
	SD_CS_HIGH();
	SPI_Transfer(0xFF);
}

static uint8_t SD_Select(uint8_t wait_ready)
{
	SD_CS_LOW();
	SPI_Transfer(0xFF);

	if (!wait_ready)
	return 1;

	if (SD_Wait_Ready(500))
	return 1;

	SD_Deselect();
	return 0;
}

static uint8_t SD_Send_Cmd_Raw(uint8_t cmd, uint32_t arg, uint8_t wait_ready)
{
	uint8_t r, i;

	SD_Deselect();

	if (!SD_Select(wait_ready))
	return 0xFF;

	SPI_Transfer(0x40 | cmd);
	SPI_Transfer((uint8_t)(arg >> 24));
	SPI_Transfer((uint8_t)(arg >> 16));
	SPI_Transfer((uint8_t)(arg >> 8));
	SPI_Transfer((uint8_t)arg);

	if (cmd == 0)
	SPI_Transfer(0x95);
	else if (cmd == 8)
	SPI_Transfer(0x87);
	else
	SPI_Transfer(0x01);

	for (i = 0; i < 10; i++)
	{
		r = SPI_Transfer(0xFF);

		if (!(r & 0x80))
		return r;
	}

	return 0xFF;
}

static uint8_t SD_Command_Init(uint8_t cmd, uint32_t arg)
{
	uint8_t r;

	if (cmd & 0x80)
	{
		cmd &= 0x7F;

		r = SD_Send_Cmd_Raw(55, 0, 0);
		if (r > 1)
		{
			SD_Deselect();
			return r;
		}
	}

	return SD_Send_Cmd_Raw(cmd, arg, 0);
}

static uint8_t SD_Command(uint8_t cmd, uint32_t arg)
{
	uint8_t r;

	if (cmd & 0x80)
	{
		cmd &= 0x7F;

		r = SD_Send_Cmd_Raw(55, 0, 1);
		if (r > 1)
		{
			SD_Deselect();
			return r;
		}
	}

	return SD_Send_Cmd_Raw(cmd, arg, 1);
}

/* ================= SD INITIALIZATION ================= */

DSTATUS disk_initialize(BYTE pdrv)
{
	uint8_t i;
	uint8_t cmd;
	uint8_t candidate = 0;
	uint8_t ocr[4];
	uint16_t n;

	if (pdrv != 0)
	return STA_NOINIT;

	CardType = 0;
	sd_init_stage = 1;
	sd_init_response = 0xFF;

	SPI_Init_Slow();
	_delay_ms(100);

	/* At least 74 dummy clocks with CS high */
	SD_CS_HIGH();
	for (i = 0; i < 12; i++)
	SPI_Transfer(0xFF);

	/* CMD0: GO_IDLE_STATE */
	for (i = 0; i < 10; i++)
	{
		sd_init_response = SD_Command_Init(0, 0);
		SD_Deselect();

		if (sd_init_response == 1)
		break;

		_delay_ms(20);
	}

	if (sd_init_response != 1)
	goto done;

	/* CMD8: SEND_IF_COND */
	sd_init_stage = 2;
	sd_init_response = SD_Command_Init(8, 0x1AA);

	if (sd_init_response == 1)
	{
		for (i = 0; i < 4; i++)
		ocr[i] = SPI_Transfer(0xFF);
		SD_Deselect();

		if (ocr[2] != 1 || ocr[3] != 0xAA)
		{
			sd_init_stage = 3;
			sd_init_response = ocr[3];
			goto done;
		}

		/* ACMD41 (HCS): SDv2 init */
		sd_init_stage = 4;
		for (n = 1500; n; n--)
		{
			sd_init_response = SD_Command_Init(0x80 | 41, 0x40000000UL);
			SD_Deselect();

			if (sd_init_response == 0)
			break;

			if (sd_init_response > 1)
			goto done;

			_delay_ms(1);
		}

		if (!n)
		goto done;

		/* CMD58: READ_OCR */
		sd_init_stage = 5;
		sd_init_response = SD_Command_Init(58, 0);

		if (sd_init_response != 0)
		{
			SD_Deselect();
			goto done;
		}

		for (i = 0; i < 4; i++)
		ocr[i] = SPI_Transfer(0xFF);
		SD_Deselect();

		candidate = CT_SD2;
		if (ocr[0] & 0x40)
		candidate |= CT_BLK;
	}
	else if (sd_init_response == 0x05)
	{
		SD_Deselect();

		/* SDv1 or MMC */
		sd_init_stage = 6;
		sd_init_response = SD_Command_Init(0x80 | 41, 0);
		SD_Deselect();

		if (sd_init_response <= 1)
		{
			cmd = 0x80 | 41;
			candidate = CT_SD1;
		}
		else
		{
			cmd = 1;
			candidate = CT_MMC;
		}

		for (n = 1500; n; n--)
		{
			sd_init_response = SD_Command_Init(cmd, 0);
			SD_Deselect();

			if (sd_init_response == 0)
			break;

			if (sd_init_response > 1)
			goto done;

			_delay_ms(1);
		}

		if (!n)
		goto done;
	}
	else
	{
		SD_Deselect();
		goto done;
	}

	/* Set 512-byte block length for SDSC / MMC */
	if (!(candidate & CT_BLK))
	{
		sd_init_stage = 7;
		sd_init_response = SD_Command_Init(16, 512);
		SD_Deselect();

		if (sd_init_response != 0)
		goto done;
	}

	CardType = candidate;
	sd_init_stage = 0;

	done:
	SD_Deselect();

	if (!CardType)
	return STA_NOINIT;

	SPI_Init_Fast();
	return 0;
}

/* ================= DISK STATUS ================= */

DSTATUS disk_status(BYTE pdrv)
{
	if (pdrv != 0 || !CardType)
	return STA_NOINIT;

	return 0;
}

/* ================= READ BLOCK ================= */

static uint8_t SD_Read_Block(BYTE *buff)
{
	uint16_t n, i;
	uint8_t token = 0xFF;

	for (n = 20000; n; n--)
	{
		token = SPI_Transfer(0xFF);
		if (token != 0xFF)
		break;

		_delay_us(10);
	}

	if (token != 0xFE)
	return 0;

	for (i = 0; i < 512; i++)
	buff[i] = SPI_Transfer(0xFF);

	/* Discard CRC */
	SPI_Transfer(0xFF);
	SPI_Transfer(0xFF);

	return 1;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
	if (pdrv != 0 || !count || !buff)
	return RES_PARERR;

	if (!CardType)
	return RES_NOTRDY;

	while (count--)
	{
		uint32_t addr = (uint32_t)sector;

		if (!(CardType & CT_BLK))
		addr *= 512UL;

		if (SD_Command(17, addr) != 0 || !SD_Read_Block(buff))
		{
			SD_Deselect();
			return RES_ERROR;
		}

		SD_Deselect();
		sector++;
		buff += 512;
	}

	return RES_OK;
}

/* ================= WRITE BLOCK ================= */

static uint8_t SD_Write_Block(const BYTE *buff)
{
	uint16_t i;
	uint8_t response;

	if (!SD_Wait_Ready(500))
	return 0;

	SPI_Transfer(0xFE);

	for (i = 0; i < 512; i++)
	SPI_Transfer(buff[i]);

	/* Dummy CRC */
	SPI_Transfer(0xFF);
	SPI_Transfer(0xFF);

	response = SPI_Transfer(0xFF);
	if ((response & 0x1F) != 0x05)
	return 0;

	return SD_Wait_Ready(1000);
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
	if (pdrv != 0 || !count || !buff)
	return RES_PARERR;

	if (!CardType)
	return RES_NOTRDY;

	while (count--)
	{
		uint32_t addr = (uint32_t)sector;

		if (!(CardType & CT_BLK))
		addr *= 512UL;

		if (SD_Command(24, addr) != 0 || !SD_Write_Block(buff))
		{
			SD_Deselect();
			return RES_ERROR;
		}

		SD_Deselect();
		sector++;
		buff += 512;
	}

	return RES_OK;
}

/* ================= DISK IOCTL ================= */

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
	if (pdrv != 0)
	return RES_PARERR;

	if (!CardType)
	return RES_NOTRDY;

	switch (cmd)
	{
		case CTRL_SYNC:
		if (SD_Select(1))
		{
			SD_Deselect();
			return RES_OK;
		}
		return RES_ERROR;

		case GET_SECTOR_SIZE:
		if (!buff)
		return RES_PARERR;
		*(WORD *)buff = 512;
		return RES_OK;

		case GET_BLOCK_SIZE:
		if (!buff)
		return RES_PARERR;
		*(DWORD *)buff = 1;
		return RES_OK;

		case GET_SECTOR_COUNT:
		/* Optional: add CSD parsing if you ever enable f_mkfs() */
		return RES_PARERR;

		default:
		return RES_PARERR;
	}
}

/* ================= FAT TIMESTAMP ================= */

DWORD get_fattime(void)
{
	return ((DWORD)(2026 - 1980) << 25)
	| ((DWORD)12 << 21)
	| ((DWORD)23 << 16);
}