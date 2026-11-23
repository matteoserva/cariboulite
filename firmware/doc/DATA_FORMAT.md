# LVDS
int13 I_DATA;
int13 Q_DATA;

Bit[31:30] |  Bit[29:16] |   Bit[15:14] |  Bit[13:0]
I_SYNC = 0b10 |  I_DATA[13:0] |  Q_SYNC = 0b01 |  Q_DATA[13:0]

# MEGAFIFO
int13 I_DATA;
int13 Q_DATA;

Bit[25:13] | Bit[12:0]
I_DATA   | Q_DATA

# SMI

4 beats per sample: beat[0], then beat[1], ...
int16_t i;
int16_t q; 

beat[0]: (i_low & 0xf8) | 0x01
beat[1]: {i_high}
beat[2]: (q_low & 0xf8) | 0x00
beat[3]: (q_high)

# kernel driver
int16_t i;
int16_t q; 
uint32_t sample; //i in lower bits, q in higher bits


before sending to SMI it applies the following transformation:
sample[31:0] = (sample[31:0] & 0xfffefffe) | 0x00000001

when receiving from SMI it applies
sample[31:0] = sample[31:0] & 0xfff8fff8

# software

This is the desired format: pair of int16_t, left aligned. with 3 LSB unused for each int16_y, little endian

array of
```
typedef struct __attribute__((__packed__)) 
{
int16_t i;
int16_t q;                                                                         
} cariboulite_sample_complex_int16;   
```
