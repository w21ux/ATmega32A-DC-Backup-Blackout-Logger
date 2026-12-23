# Automatic DC Backup Power System & Blackout Logger

  An embedded power management system developed using the ATmega32A microcontroller to provide automatic DC backup power, detect power failures and monitor power supply status in real time.

# Project Overview
  The system automatically switches between the primary DC power supply and a rechargeable battery backup using a Schottky diode-based power switching circuit.

The ATmega32A monitors the primary supply through its ADC peripheral and provides visual and audible notifications during power failure and restoration. An SD card logging feature is integrated into the firmware for recording blackout events.

# Features

- Automatic switching between primary and backup power
- Real-time power failure detection using ADC
- Rechargeable battery backup
- LCD-based power status display
- LED status indicators
- Audible blackout alerts using a buzzer
- SPI-based SD card interfacing
- FatFs file system integration
- Embedded C firmware development

# COMPONENTS 
# Component                |      # Purpose 

- ATmega32A                     - Main microcontroller
- 16 MHz Crystal                - External clock source
- 18650 Li-ion Battery          - Backup power source
- TP4056                        - Battery charging module
- MT3608                        - DC voltage boost converter
- 1N5819 Schottky Diodes        - Automatic power switching
- 16×2 I2C LCD                  - Power status display
- MicroSD Card Module           - Blackout event storage
- Buzzer                        - Audible notification
- LEDs                          - Power status indication
- Resistors                     - Voltage sensing and current limiting
- Capacitors                    - Power supply stabilization

# Working Principle

1. During normal operation, the primary DC supply powers the system.
2. The microcontroller continuously monitors the primary supply voltage using ADC.
3. Then the primary supply fails, the diode-based circuit allows the battery backup to power the system.
4. The LCD displays the power failure status, and the buzzer and LED indicators provide notifications.
5. When the primary supply is restored, the system returns to normal operation.
6. The SD card logging feature is designed to store power failure and restoration events.

