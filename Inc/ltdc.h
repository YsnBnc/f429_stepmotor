
#ifndef INC_LTDC_H_
#define INC_LTDC_H_

#include <stdlib.h>
#include <stdint.h>

void LTDC_INIT(void);
void ltdc_write(const char *word, int32_t column_index);
void touch_task(uint16_t BTN_X, uint16_t BTN_Y);
void draw_button(const uint16_t *img, uint16_t x0, uint16_t y0, uint8_t pressed, uint8_t IMG_W, uint8_t IMG_H);
void clear_screen(uint16_t color);

#endif /* INC_LTDC_H_ */
