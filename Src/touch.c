#include <stm32f429xx.h>
#include "touch.h"

#define STMPE811_WR   0x82U            // 0x41 << 1, write
#define STMPE811_RD   0x83U            // 0x41 << 1 | 1, read
#define I2C_TIMEOUT   100000U

static void delay_ms(uint32_t ms)
{
	for (uint32_t i = 0U; i < ms; i++)
		{
			SysTick->LOAD = 22499U;
			SysTick->VAL = 0U;
			SysTick->CTRL = SysTick_CTRL_ENABLE_Msk;
			while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U){}
			SysTick->CTRL = 0U;
		}
}


static void touch_gpio_init(void){
	RCC->APB1ENR |= RCC_APB1ENR_I2C3EN;

	GPIOA->MODER &= ~(3U<<16);
	GPIOC->MODER &= ~(3U<<18);
	GPIOA->MODER |= (2U<<16);
	GPIOC->MODER |= (2U<<18);

	GPIOA->PUPDR |= (1U<<16);
	GPIOC->PUPDR |= (1U<<18);

	GPIOA->OSPEEDR |= (2U<<16);
	GPIOC->OSPEEDR |= (2U<<18);

	GPIOA->OTYPER |= (1U<<8);
	GPIOC->OTYPER |= (1U<<9);

	GPIOA->AFR[1] |= (4U << 0);
	GPIOC->AFR[1] |= (4U << 4);
}

static void i2c3_init(void){
	I2C3->CR1 &= ~(1U << 0);
	I2C3->CR1 |= (1U << 10);
	I2C3->CR2 = 0x8;
	I2C3->CCR = 0x28;
	I2C3->TRISE = 0x9;
	I2C3->CR1 |= (1U << 0);
}

static int i2c3_wait_sr1(uint32_t mask)
{
    uint32_t t = I2C_TIMEOUT;
    while (!(I2C3->SR1 & mask)) {
        if (I2C3->SR1 & I2C_SR1_AF) return -1;   /* no ACK from the chip */
        if (--t == 0) return -1;                 /* timeout */
    }
    return 0;
}

/* Release the bus after an error so the next attempt starts clean. */
static void i2c3_abort(void)
{
    I2C3->SR1 &= ~I2C_SR1_AF;
    I2C3->CR1 |= I2C_CR1_STOP;
    I2C3->CR1 |= I2C_CR1_ACK;
}

// Read one byte from STMPE811 register 'reg'. Returns 0 on success, -1 on error.
int i2c3_read_reg(uint8_t reg, uint8_t *out)
{
    uint32_t t = I2C_TIMEOUT;

    // Wait for the bus to be free
    while (I2C3->SR2 & I2C_SR2_BUSY) {
        if (--t == 0) return -1;
    }

    // Start
    I2C3->CR1 |= I2C_CR1_START;
    if (i2c3_wait_sr1(I2C_SR1_SB)) goto fail;

    // Write address, clear ADDR by reading SR1 then SR2
    I2C3->DR = STMPE811_WR;
    if (i2c3_wait_sr1(I2C_SR1_ADDR)) goto fail;
    (void)I2C3->SR1;
    (void)I2C3->SR2;

    // Send register index
    if (i2c3_wait_sr1(I2C_SR1_TXE)) goto fail;
    I2C3->DR = reg;
    if (i2c3_wait_sr1(I2C_SR1_BTF)) goto fail;

    // Repeated start
    I2C3->CR1 |= I2C_CR1_START;
    if (i2c3_wait_sr1(I2C_SR1_SB)) goto fail;

    // Read address
    I2C3->DR = STMPE811_RD;
    if (i2c3_wait_sr1(I2C_SR1_ADDR)) goto fail;

    // Single-byte receive: NACK it, clear ADDR, then STOP
    I2C3->CR1 &= ~I2C_CR1_ACK;
    (void)I2C3->SR1;
    (void)I2C3->SR2;
    I2C3->CR1 |= I2C_CR1_STOP;

    // Get the byte
    if (i2c3_wait_sr1(I2C_SR1_RXNE)) goto fail;
    *out = (uint8_t)I2C3->DR;

    // Restore ACK for later multi-byte reads
    I2C3->CR1 |= I2C_CR1_ACK;
    return 0;

fail:
    i2c3_abort();
    return -1;
}

// Returns 0x0811 if the STMPE811 answers correctly, 0xFFFF on I2C error.
uint16_t touch_read_id(void)
{
    uint8_t hi, lo;
    if (i2c3_read_reg(0x00, &hi)) return 0xFFFF;
    if (i2c3_read_reg(0x01, &lo)) return 0xFFFF;
    return ((uint16_t)hi << 8) | lo;
}



static int i2c3_write_reg(uint8_t reg, uint8_t val)
{
    uint32_t t = I2C_TIMEOUT;
    while (I2C3->SR2 & I2C_SR2_BUSY) { if (--t == 0) return -1; }

    I2C3->CR1 |= I2C_CR1_START;
    if (i2c3_wait_sr1(I2C_SR1_SB)) goto fail;

    I2C3->DR = STMPE811_WR;
    if (i2c3_wait_sr1(I2C_SR1_ADDR)) goto fail;
    (void)I2C3->SR1; (void)I2C3->SR2;

    if (i2c3_wait_sr1(I2C_SR1_TXE)) goto fail;
    I2C3->DR = reg;
    if (i2c3_wait_sr1(I2C_SR1_TXE)) goto fail;
    I2C3->DR = val;
    if (i2c3_wait_sr1(I2C_SR1_BTF)) goto fail;

    I2C3->CR1 |= I2C_CR1_STOP;
    return 0;

fail:
    i2c3_abort();
    return -1;
}

static int i2c3_read_buf(uint8_t reg, uint8_t *buf, uint8_t n)
{
    uint32_t t = I2C_TIMEOUT;
    while (I2C3->SR2 & I2C_SR2_BUSY) { if (--t == 0) return -1; }

    I2C3->CR1 |= I2C_CR1_ACK;
    I2C3->CR1 |= I2C_CR1_START;
    if (i2c3_wait_sr1(I2C_SR1_SB)) goto fail;

    I2C3->DR = STMPE811_WR;
    if (i2c3_wait_sr1(I2C_SR1_ADDR)) goto fail;
    (void)I2C3->SR1; (void)I2C3->SR2;

    if (i2c3_wait_sr1(I2C_SR1_TXE)) goto fail;
    I2C3->DR = reg;
    if (i2c3_wait_sr1(I2C_SR1_BTF)) goto fail;

    I2C3->CR1 |= I2C_CR1_START;
    if (i2c3_wait_sr1(I2C_SR1_SB)) goto fail;
    I2C3->DR = STMPE811_RD;
    if (i2c3_wait_sr1(I2C_SR1_ADDR)) goto fail;
    (void)I2C3->SR1; (void)I2C3->SR2;

    while (n > 3) {                                  /* all but the last 3 bytes */
        if (i2c3_wait_sr1(I2C_SR1_RXNE)) goto fail;
        *buf++ = (uint8_t)I2C3->DR;
        n--;
    }
    if (i2c3_wait_sr1(I2C_SR1_BTF)) goto fail;       /* 3 bytes left */
    I2C3->CR1 &= ~I2C_CR1_ACK;
    *buf++ = (uint8_t)I2C3->DR;                      /* N-2 */
    I2C3->CR1 |= I2C_CR1_STOP;
    *buf++ = (uint8_t)I2C3->DR;                      /* N-1 */
    if (i2c3_wait_sr1(I2C_SR1_RXNE)) goto fail;
    *buf   = (uint8_t)I2C3->DR;                      /* N   */

    I2C3->CR1 |= I2C_CR1_ACK;
    return 0;

fail:
    i2c3_abort();
    return -1;
}


uint8_t get_touch(uint16_t *x, uint16_t *y)
{
    static uint8_t skip = 0;
    uint8_t s, size, d[4];

    if (i2c3_read_reg(0x40, &s)) return TOUCH_NULL; // I2C error is not a release

    if (!(s & 0x80)) { //Finger up
        i2c3_write_reg(0x4B, 0x01);
        i2c3_write_reg(0x4B, 0x00);
        skip = 2; // Drop the first 2 samples of the next touch
        return TOUCH_NONE;
    }

    if (i2c3_read_reg(0x4C, &size) || size == 0) return TOUCH_NULL;
    if (i2c3_read_buf(0xD7, d, 4))               return TOUCH_NULL;

    i2c3_write_reg(0x4B, 0x01);  // Reset FIFO
    i2c3_write_reg(0x4B, 0x00);

    if (skip) { skip--; return TOUCH_NULL; } // Touch-Down samples are unreliable

    uint32_t v  = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) |
                  ((uint32_t)d[2] << 8)  |  d[3];
    int32_t rx = (v >> 20) & 0xFFF;
    int32_t ry = (v >> 8)  & 0xFFF;

    ry = (ry - 360) / 11;
    rx = ((rx <= 3000) ? 3870 - rx : 3800 - rx) / 15;
    if (rx < 0) {rx = 0;}  if (rx > 239) {rx = 239;}
    if (ry < 0) {ry = 0;}  if (ry > 319) {ry = 319;}

    *x = (uint16_t)rx;
    *y = (uint16_t)ry;
    return TOUCH_DOWN;
}

static void stmpe811_init(void)
{
    uint8_t v;

    i2c3_write_reg(0x03, 0x02);          /* SYS_CTRL1: soft reset */
    delay_ms(10);
    i2c3_write_reg(0x03, 0x00);
    delay_ms(10);

    i2c3_read_reg(0x04, &v);             /* SYS_CTRL2: enable TS + ADC clocks */
    i2c3_write_reg(0x04, v & ~0x03);

    i2c3_read_reg(0x17, &v);             /* GPIO_AF: pins 4-7 to touch function */
    i2c3_write_reg(0x17, v & ~0xF0);

    i2c3_write_reg(0x20, 0x49);          /* ADC_CTRL1 */
    delay_ms(2);
    i2c3_write_reg(0x21, 0x01);          /* ADC_CTRL2 */
    i2c3_write_reg(0x41, 0x9A);          /* TSC_CFG */
    i2c3_write_reg(0x4A, 0x01);          /* FIFO_TH */
    i2c3_write_reg(0x4B, 0x01);          /* FIFO_STA: reset */
    i2c3_write_reg(0x4B, 0x00);
    i2c3_write_reg(0x56, 0x07);          /* TSC_FRACTION_Z */
    i2c3_write_reg(0x58, 0x01);          /* TSC_I_DRIVE */
    i2c3_write_reg(0x40, 0x01);          /* TSC_CTRL: enable */
    i2c3_write_reg(0x0B, 0xFF);          /* clear interrupts */
}

//PG14 LED for touch errors
static void error(void){
	GPIOG->MODER &= ~(3U << 28);
	GPIOG->MODER |=  (1U << 28);
	GPIOG->BSRR   =  (1U << 14);
}

void TOUCH_INIT(void){

	touch_gpio_init();
	i2c3_init();

	uint16_t id = touch_read_id();
	if(id != 0x0811) error();

	stmpe811_init();

}

