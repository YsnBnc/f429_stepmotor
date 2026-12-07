#include <stdint.h>
#include "stm32f429xx.h"
#include "touch.h"
#include "ltdc.h"
#include "buttons.h"

#define DIR_PIN      6U
#define STEP_PIN     4U
#define MS1_PIN      12U

#define STEP_HIGH_US    2U
#define STEP_PERIOD_US  2000U
#define CHUNK_STEPS     20U

typedef struct{
	uint8_t x;
	uint8_t y;
	uint8_t IMG_W;
	uint8_t IMG_H;
} button_borders;

volatile uint8_t dir_high = 0;
volatile uint8_t half_set = 0;

enum PAGE { MAIN_PAGE, SETUP_PAGE };
enum ACTIVE{STATE_START, STATE_STOP, STATE_SETUP};
enum SETUP_OPT {HALF, FULL, FWD, BWD};

enum SETUP_OPT step_conf = FULL;
enum SETUP_OPT dir_conf = FWD;
enum ACTIVE act = STATE_STOP;
enum PAGE page = MAIN_PAGE;

//Hitbox coordinates and borders
static const button_borders main_bb[3] = {
    {  25, 211, 192, 84 },   //START
    {  25, 118, 192, 84 },   //STOP
    {  25,  25, 192, 84 },   //SETUP
};

static const button_borders setup_bb[5] = {
    {  25, 211,  84, 84 },   //STEP_FULL
    { 132, 211,  84, 84 },   //STEP_HALF
    {  25, 118,  84, 84 },   //DIR_FWD
    { 132, 118,  84, 84 },   //DIR_BWD
    {  25,  25, 192, 84 },   //BACK
};

//Configure AHB1 180MHz APB1 45MHz APB2 90Mhz
static void SYS_CLK_INIT(void){
	RCC->APB1ENR |= RCC_APB1ENR_PWREN;

	PWR->CR &= ~(3UL << 14);
	PWR->CR |= (3UL << 14);
	RCC->CR |= RCC_CR_HSEON;

	while ((RCC->CR & RCC_CR_HSERDY) == 0U){}

	RCC->PLLCFGR =
		(8UL << RCC_PLLCFGR_PLLM_Pos)
		| (360UL << RCC_PLLCFGR_PLLN_Pos)
		| (0UL << RCC_PLLCFGR_PLLP_Pos)
		| RCC_PLLCFGR_PLLSRC_HSE;

	RCC->CR |= RCC_CR_PLLON;
	PWR->CR |= PWR_CR_ODEN;

	while ((PWR->CSR & PWR_CSR_ODRDY) == 0U){}

	PWR->CR |= PWR_CR_ODSWEN;

	while ((PWR->CSR & PWR_CSR_ODSWRDY) == 0U){}

	FLASH->ACR =
			FLASH_ACR_ICEN
			| FLASH_ACR_DCEN
		    | FLASH_ACR_PRFTEN
		    | FLASH_ACR_LATENCY_5WS;
	RCC->CFGR &= ~(RCC_CFGR_HPRE |
			RCC_CFGR_PPRE1 |
			RCC_CFGR_PPRE2);
	RCC->CFGR |= RCC_CFGR_HPRE_DIV1
			| RCC_CFGR_PPRE1_DIV4
			| RCC_CFGR_PPRE2_DIV2;

	while ((RCC->CR & RCC_CR_PLLRDY) == 0U){}

	RCC->CFGR &= ~RCC_CFGR_SW;
	RCC->CFGR |= RCC_CFGR_SW_PLL;

	while ((RCC->CFGR & RCC_CFGR_SWS)!= RCC_CFGR_SWS_PLL){}
}

//Microsecond delay with SysTick
static void delay_us(uint32_t us)
{
    if (us == 0U) return;

    uint32_t ticks = (us * 45U + 1U) / 2U;

    SysTick->LOAD = ticks - 1U;
    SysTick->VAL  = 0U;
    SysTick->CTRL = SysTick_CTRL_ENABLE_Msk;
    while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U) {}
    SysTick->CTRL = 0U;
}

static void STEP_GPIO_INIT(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    (void)RCC->AHB1ENR;

    GPIOB->MODER &= ~((3U << (DIR_PIN * 2U)) | (3U << (STEP_PIN * 2U)) |
                      (3U << (MS1_PIN * 2U)));
    GPIOB->MODER |=  ((1U << (DIR_PIN * 2U)) | (1U << (STEP_PIN * 2U)) |
                      (1U << (MS1_PIN * 2U)));

    GPIOB->OTYPER  &= ~((1U << DIR_PIN) | (1U << STEP_PIN) | (1U << MS1_PIN));
    GPIOB->OSPEEDR |=  ((2U << (DIR_PIN * 2U)) | (2U << (STEP_PIN * 2U)));
    GPIOB->PUPDR   &= ~((3U << (DIR_PIN * 2U)) | (3U << (STEP_PIN * 2U)));

    GPIOB->BSRR = (1U << (DIR_PIN + 16U)) | (1U << (STEP_PIN + 16U)) |
                  (1U << (MS1_PIN + 16U));
}

static void step_set_dir(void) {
    if (dir_high) GPIOB->BSRR = (1U << DIR_PIN);
    else          GPIOB->BSRR = (1U << (DIR_PIN + 16U));
}

static void step_run(void) {

    step_set_dir();
    GPIOB->BSRR = half_set ? (1U << MS1_PIN) : (1U << (MS1_PIN + 16U));
    delay_us(5U);

    const uint32_t period = half_set ? (STEP_PERIOD_US / 2U) : STEP_PERIOD_US;
    const uint32_t steps  = half_set ? (CHUNK_STEPS * 2U)    : CHUNK_STEPS;

    for (uint32_t i = 0U; i < steps; i++) {
        if (act != STATE_START) break;

        GPIOB->BSRR = (1U << STEP_PIN);
        delay_us(STEP_HIGH_US);
        GPIOB->BSRR = (1U << (STEP_PIN + 16U));
        delay_us(period - STEP_HIGH_US);
    }
}

static int8_t button_at(const button_borders *tbl, uint8_t n, uint16_t x, uint16_t y)
{
    for (uint8_t i = 0; i < n; i++) {
        if (x >= tbl[i].x && x < tbl[i].x + tbl[i].IMG_W &&
            y >= tbl[i].y && y < tbl[i].y + tbl[i].IMG_H)
            return (int8_t)i;
    }
    return -1;
}

static void button_action(enum PAGE p, uint8_t id)
{
    if (p == MAIN_PAGE) {
        switch (id) {
        case 0: act = STATE_START; break;
        case 1: act = STATE_STOP;  break;
        case 2: page = SETUP_PAGE; break;
        }
    } else {
        switch (id) {
        case 0: step_conf = FULL; half_set = 0; break;
        case 1: step_conf = HALF; half_set = 1; break;
        case 2: dir_conf = FWD;   dir_high = 0; break;
        case 3: dir_conf = BWD;   dir_high = 1; break;
        case 4: page = MAIN_PAGE; break;
        }
    }
}

static void draw_page(enum PAGE p)
{
    if (p == MAIN_PAGE) {
        draw_button(START, 25,  25, act == STATE_START, 192, 84);
        draw_button(STOP,  25, 118, act == STATE_STOP,  192, 84);
        draw_button(SETUP, 25, 211, 0,                  192, 84);
    } else {
        draw_button(STEP_FULL, 25,  25,  step_conf == FULL, 84, 84);
        draw_button(STEP_HALF, 132, 25,  step_conf == HALF, 84, 84);
        draw_button(DIR_FWD,   25,  118, dir_conf == FWD,   84, 84);
        draw_button(DIR_BWD,   132, 118, dir_conf == BWD,   84, 84);
        draw_button(BACK,      25,  211, 0,                 192, 84);
    }
}

static void touch_process(void)
{
    static int8_t armed = -1;
    uint16_t tx, ty;

    int8_t t = get_touch(&tx, &ty);
    if (t == TOUCH_NULL) return;

    if (t == TOUCH_DOWN) {
        int8_t id = (page == MAIN_PAGE) ? button_at(main_bb, 3, tx, ty)
                                        : button_at(setup_bb, 5, tx, ty);
        if (armed == -1){
        	armed = (id >= 0) ? id : -2; //Latch first button
        }
        else if (id != armed){
        	armed = -2;  //Cancel
        }
    } else { //Finger released
        if (armed >= 0){
        	button_action(page, (uint8_t)armed);
        }
        armed = -1;
    }
}

int main(void) {
	SYS_CLK_INIT();
	LTDC_INIT();
	TOUCH_INIT();
    STEP_GPIO_INIT();

    static enum PAGE       active_page = (enum PAGE)0xFF;
    static enum ACTIVE     active_act  = (enum ACTIVE)0xFF;
    static enum SETUP_OPT  active_step = (enum SETUP_OPT)0xFF;
    static enum SETUP_OPT  active_dir  = (enum SETUP_OPT)0xFF;

    while (1) {
    	touch_process();
    	if (page != active_page || act != active_act ||
    			step_conf != active_step || dir_conf != active_dir) {

    		if (page != active_page) clear_screen(0x0000);   /* only when the page changes */
    		draw_page(page);

    		active_page = page;
    		active_act  = act;
    		active_step = step_conf;
    		active_dir  = dir_conf;
    	}
    	step_run();
    }
}
