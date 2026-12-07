#ifndef TOUCH_H_
#define TOUCH_H_

#define TOUCH_NULL  (-1)
#define TOUCH_NONE        0
#define TOUCH_DOWN        1

void TOUCH_INIT(void);
int i2c3_read_reg(uint8_t reg, uint8_t *out);
uint8_t get_touch(uint16_t *x, uint16_t *y);

#endif /* TOUCH_H_ */
