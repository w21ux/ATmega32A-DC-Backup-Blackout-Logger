#define F_CPU 16000000UL

#include <avr/io.h>
#include <avr/eeprom.h>
#include <util/delay.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define FAILURE_LED PD5
#define RESTORE_LED PD6
#define BUZZER      PD7

#define SDA_PIN PC1
#define SCL_PIN PC0

#define LCD_ADDRESS 0x27
#define RTC_ADDRESS 0x68

#define ADC_FAIL_THRESHOLD    350
#define ADC_RESTORE_THRESHOLD 450

#define RECORD_SIZE 32
#define MAX_RECORDS 32

uint8_t power_failed = 0;
uint8_t log_count = 0;

/* ========== GPIO ========== */

void GPIO_Init(void)
{
	DDRD |= (1 << FAILURE_LED) |
	(1 << RESTORE_LED) |
	(1 << BUZZER);

	PORTD &= ~((1 << FAILURE_LED) |
	(1 << RESTORE_LED) |
	(1 << BUZZER));
}

/* ========== ADC ========== */

void ADC_Init(void)
{
	DDRA &= ~(1 << PA0);
	PORTA &= ~(1 << PA0);

	ADMUX = (1 << REFS0);

	ADCSRA = (1 << ADEN) |
	(1 << ADPS2) |
	(1 << ADPS1) |
	(1 << ADPS0);
}

uint16_t ADC_Read(uint8_t channel)
{
	ADMUX = (1 << REFS0) | (channel & 0x0F);

	ADCSRA |= (1 << ADSC);

	while (ADCSRA & (1 << ADSC));

	return ADC;
}

/* ========== SOFTWARE I2C ========== */

void SDA_Low(void)
{
	PORTC &= ~(1 << SDA_PIN);
	DDRC |= (1 << SDA_PIN);
}

void SDA_Release(void)
{
	DDRC &= ~(1 << SDA_PIN);
}

void SCL_Low(void)
{
	PORTC &= ~(1 << SCL_PIN);
	DDRC |= (1 << SCL_PIN);
}

void SCL_Release(void)
{
	DDRC &= ~(1 << SCL_PIN);
}

void I2C_Init(void)
{
	PORTC &= ~((1 << SDA_PIN) |
	(1 << SCL_PIN));

	SDA_Release();
	SCL_Release();
}

uint8_t I2C_Start(void)
{
	SDA_Release();
	SCL_Release();

	_delay_us(5);

	if (!(PINC & (1 << SDA_PIN)) ||
	!(PINC & (1 << SCL_PIN)))
	return 0;

	SDA_Low();
	_delay_us(5);

	SCL_Low();

	return 1;
}

void I2C_Stop(void)
{
	SDA_Low();
	_delay_us(5);

	SCL_Release();
	_delay_us(5);

	SDA_Release();
	_delay_us(5);
}

uint8_t I2C_Write(uint8_t data)
{
	uint8_t i, ack;

	for (i = 0; i < 8; i++)
	{
		if (data & 0x80)
		SDA_Release();
		else
		SDA_Low();

		_delay_us(5);

		SCL_Release();
		_delay_us(5);

		SCL_Low();
		_delay_us(5);

		data <<= 1;
	}

	SDA_Release();
	_delay_us(5);

	SCL_Release();
	_delay_us(5);

	ack = !(PINC & (1 << SDA_PIN));

	SCL_Low();

	return ack;
}

uint8_t I2C_Read(uint8_t ack)
{
	uint8_t data = 0;
	uint8_t i;

	SDA_Release();

	for (i = 0; i < 8; i++)
	{
		data <<= 1;

		SCL_Release();
		_delay_us(5);

		if (PINC & (1 << SDA_PIN))
		data |= 1;

		SCL_Low();
		_delay_us(5);
	}

	if (ack)
	SDA_Low();
	else
	SDA_Release();

	_delay_us(5);

	SCL_Release();
	_delay_us(5);

	SCL_Low();
	SDA_Release();
	_delay_us(5);

	return data;
}

/* ========== LCD ========== */

#define LCD_BACKLIGHT 0x08
#define LCD_ENABLE    0x04
#define LCD_RS        0x01

void LCD_Expander(uint8_t data)
{
	if (!I2C_Start())
	return;

	I2C_Write(LCD_ADDRESS << 1);
	I2C_Write(data | LCD_BACKLIGHT);

	I2C_Stop();
}

void LCD_Nibble(uint8_t data, uint8_t rs)
{
	data &= 0xF0;

	if (rs)
	data |= LCD_RS;

	LCD_Expander(data);
	LCD_Expander(data | LCD_ENABLE);

	_delay_us(2);

	LCD_Expander(data & ~LCD_ENABLE);

	_delay_us(60);
}

void LCD_Byte(uint8_t data, uint8_t rs)
{
	LCD_Nibble(data & 0xF0, rs);
	LCD_Nibble((data << 4) & 0xF0, rs);
}

void LCD_Command(uint8_t cmd)
{
	LCD_Byte(cmd, 0);

	if (cmd == 0x01 || cmd == 0x02)
	_delay_ms(2);
}

void LCD_Print(const char *str)
{
	while (*str)
	LCD_Byte(*str++, 1);
}

void LCD_Init(void)
{
	_delay_ms(60);

	LCD_Expander(LCD_BACKLIGHT);

	_delay_ms(20);

	LCD_Nibble(0x30, 0);
	_delay_ms(5);

	LCD_Nibble(0x30, 0);
	_delay_us(200);

	LCD_Nibble(0x30, 0);
	_delay_us(200);

	LCD_Nibble(0x20, 0);
	_delay_us(200);

	LCD_Command(0x28);
	LCD_Command(0x08);
	LCD_Command(0x01);
	LCD_Command(0x06);
	LCD_Command(0x0C);
}

void LCD_Show(const char *line1, const char *line2)
{
	LCD_Command(0x01);

	LCD_Command(0x80);
	LCD_Print(line1);

	LCD_Command(0xC0);
	LCD_Print(line2);
}

/* ========== RTC DS3231 ========== */

uint8_t BCD_To_Decimal(uint8_t value)
{
	return ((value >> 4) * 10) +
	(value & 0x0F);
}

void RTC_Get_Time(char *buffer)
{
	uint8_t r[7];
	uint8_t i, hour;

	if (!I2C_Start() ||
	!I2C_Write(RTC_ADDRESS << 1) ||
	!I2C_Write(0) ||
	!I2C_Start() ||
	!I2C_Write((RTC_ADDRESS << 1) | 1))
	{
		I2C_Stop();
		strcpy(buffer, "RTC ERROR");
		return;
	}

	for (i = 0; i < 7; i++)
	r[i] = I2C_Read(i < 6);

	I2C_Stop();

	if (r[2] & 0x40)
	{
		hour = BCD_To_Decimal(r[2] & 0x1F) % 12;

		if (r[2] & 0x20)
		hour += 12;
	}
	else
	{
		hour = BCD_To_Decimal(r[2] & 0x3F);
	}

	if (BCD_To_Decimal(r[0] & 0x7F) > 59 ||
	BCD_To_Decimal(r[1] & 0x7F) > 59 ||
	hour > 23 ||
	BCD_To_Decimal(r[4] & 0x3F) < 1 ||
	BCD_To_Decimal(r[4] & 0x3F) > 31 ||
	BCD_To_Decimal(r[5] & 0x1F) < 1 ||
	BCD_To_Decimal(r[5] & 0x1F) > 12 ||
	BCD_To_Decimal(r[6]) > 99)
	{
		strcpy(buffer, "RTC ERROR");
		return;
	}

	snprintf(buffer, 24,
	"%04u-%02u-%02u %02u:%02u:%02u",
	(unsigned)(2000 +
	((r[5] & 0x80) ? 100 : 0) +
	BCD_To_Decimal(r[6])),
	(unsigned)BCD_To_Decimal(r[5] & 0x1F),
	(unsigned)BCD_To_Decimal(r[4] & 0x3F),
	(unsigned)hour,
	(unsigned)BCD_To_Decimal(r[1] & 0x7F),
	(unsigned)BCD_To_Decimal(r[0] & 0x7F));
}

/* ========== EEPROM LOGGER ========== */

void EEPROM_Init(void)
{
	uint16_t address;

	log_count = 0;

	while (log_count < MAX_RECORDS)
	{
		address = log_count * RECORD_SIZE;

		if (eeprom_read_byte(
		(uint8_t *)(uintptr_t)(address + 30)) != '\r' ||
		eeprom_read_byte(
		(uint8_t *)(uintptr_t)(address + 31)) != '\n')
		{
			break;
		}

		log_count++;
	}
}

void Log_Event(const char *event)
{
	char timestamp[24];
	char record[32];
	char display[17];

	uint16_t address;
	uint8_t length;

	if (log_count >= MAX_RECORDS)
	{
		LCD_Show("EEPROM FULL", "EVENT NOT SAVED");
		_delay_ms(1500);
		return;
	}

	RTC_Get_Time(timestamp);

	memset(record, ' ', sizeof(record));

	snprintf(record, 30,
	"%s,%s", timestamp, event);

	length = strlen(record);

	while (length < 30)
	record[length++] = ' ';

	record[30] = '\r';
	record[31] = '\n';

	address = log_count * RECORD_SIZE;

	/* Invalidate incomplete record first */

	eeprom_update_byte(
	(uint8_t *)(uintptr_t)(address + 31), 0xFF);

	/* Write the event */

	eeprom_update_block(
	record,
	(void *)(uintptr_t)address,
	31);

	/* Mark the record complete */

	eeprom_update_byte(
	(uint8_t *)(uintptr_t)(address + 31), '\n');

	eeprom_busy_wait();

	log_count++;

	snprintf(display, sizeof(display),
	"Records: %u/32",
	(unsigned)log_count);

	LCD_Show("LOG SAVED", display);

	_delay_ms(1000);
}

/* ========== POWER FAILURE ========== */

void Power_Failure(void)
{
	power_failed = 1;

	PORTD |= (1 << FAILURE_LED);
	PORTD &= ~(1 << RESTORE_LED);

	PORTD |= (1 << BUZZER);
	_delay_ms(400);
	PORTD &= ~(1 << BUZZER);

	LCD_Show("POWER FAILURE!", "BATTERY ACTIVE");

	_delay_ms(1000);

	Log_Event("FAIL");

	LCD_Show("POWER FAILURE!", "BATTERY ACTIVE");
}

/* ========== POWER RESTORED ========== */

void Power_Restored(void)
{
	power_failed = 0;

	PORTD &= ~(1 << FAILURE_LED);
	PORTD |= (1 << RESTORE_LED);

	PORTD |= (1 << BUZZER);
	_delay_ms(400);
	PORTD &= ~(1 << BUZZER);

	LCD_Show("POWER RESTORED", "MAIN SUPPLY OK");

	_delay_ms(1000);

	Log_Event("RESTORE");

	LCD_Show("MAIN POWER OK", "BACKUP READY");
}

/* ========== MAIN ========== */

int main(void)
{
	uint16_t adc_value;
	char display[17];

	GPIO_Init();
	ADC_Init();
	I2C_Init();
	EEPROM_Init();

	_delay_ms(500);

	LCD_Init();

	LCD_Show("BACKUP SYSTEM", "INITIALIZING...");
	_delay_ms(1000);

	snprintf(display, sizeof(display),
	"Records: %u/32",
	(unsigned)log_count);

	LCD_Show("EEPROM READY", display);
	_delay_ms(1500);

	Log_Event("START");

	if (ADC_Read(0) < ADC_FAIL_THRESHOLD)
	{
		Power_Failure();
	}
	else
	{
		PORTD |= (1 << RESTORE_LED);

		LCD_Show("MAIN POWER OK", "BACKUP READY");
	}

	while (1)
	{
		adc_value = ADC_Read(0);

		if (!power_failed &&
		adc_value < ADC_FAIL_THRESHOLD)
		{
			_delay_ms(20);

			if (ADC_Read(0) < ADC_FAIL_THRESHOLD)
			Power_Failure();
		}

		else if (power_failed &&
		adc_value > ADC_RESTORE_THRESHOLD)
		{
			_delay_ms(50);

			if (ADC_Read(0) > ADC_RESTORE_THRESHOLD)
			Power_Restored();
		}

		_delay_ms(100);
	}
}