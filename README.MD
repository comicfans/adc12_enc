most MCU adc using 12bit value range
rp2040/2350/stm32/esp32

rp2040/2350: 500k SPS   =  1 MB/S 
stm32g4 4M SPS          =  8 MB/s
esp32   2M sps          =  4 MB/s

these mcu only support USB1 FUll speed 12Mbits = 1.5 MB/S which pose the limits of adc => host development
vbyte / stream vbyte should be suitable for this


2bit control stream


0 0 => next 6 bit is 12 bit value low 6bit

0 1 => 12 bit value high 6bit

1 0 => 3 x 2 bit value

1 1 => 2 x 3 bit delta

if left bits inside the byte doesn't fit, waste that









