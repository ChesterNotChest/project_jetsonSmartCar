//编码器初始化函数
void encoder_init(void)
{
//初始化编码器的IO口
encoder_input_gpio_init();
//初始化编码器需要的外部中断
encoder_exint_init();
}
//编码器需要的外部中断的初始化函数
static void encoder_exint_init(void)
{
exint_init_type exint_init_struct;
crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOA, GPIO_PINS_SOURCE2);
gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE0);
gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE9);
gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE13);
exint_default_para_init(&exint_init_struct);
exint_init_struct.line_enable = TRUE;
exint_init_struct.line_mode = EXINT_LINE_INTERRUPUT;
exint_init_struct.line_select = EXINT_LINE_0 | EXINT_LINE_2 | EXINT_LINE_9 | EXINT_LINE_13;
exint_init_struct.line_polarity = EXINT_TRIGGER_BOTH_EDGE;
exint_init(&exint_init_struct);
nvic_priority_group_config(NVIC_PRIORITY_GROUP_4);
nvic_irq_enable(EXINT0_IRQn, 1, 0);
nvic_irq_enable(EXINT2_IRQn, 1, 0);
nvic_irq_enable(EXINT9_5_IRQn, 1, 0);
nvic_irq_enable(EXINT15_10_IRQn, 1, 0);
}
//编码器的IO口初始化函数
static void encoder_input_gpio_init(void)
{
gpio_init_type gpio_init_struct;
crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
gpio_default_para_init(&gpio_init_struct);
gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
gpio_init_struct.gpio_mode = GPIO_MODE_INPUT;
gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
// gpio_init_struct.gpio_pins = GPIO_PINS_3;
gpio_init_struct.gpio_pins = GPIO_PINS_3|GPIO_PINS_2;
gpio_init(GPIOA, &gpio_init_struct);
// gpio_init_struct.gpio_pins = GPIO_PINS_0 | GPIO_PINS_9 | GPIO_PINS_15;
gpio_init_struct.gpio_pins = GPIO_PINS_0 |GPIO_PINS_1|GPIO_PINS_8| GPIO_PINS_9 | GPIO_PINS_12|GPIO_PINS_13;
gpio_init(GPIOB, &gpio_init_struct);
}
//电机初始化
void motor_init(void)
{
//时钟初始化
motor_crm_configuration();
//gpio初始化
motor_gpio_configuration();
//TMR定时器初始化
motor_tmr_configuration();
}
static void motor_crm_configuration(void)
{
crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_TMR1_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_TMR2_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_TMR4_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_TMR9_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);
}
static void motor_gpio_configuration(void)
{
gpio_init_type gpio_init_struct = {0};
gpio_init_struct.gpio_pins = GPIO_PINS_0 | GPIO_PINS_1;
gpio_init_struct.gpio_mode = GPIO_MODE_MUX;
gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
gpio_init(GPIOA, &gpio_init_struct);
gpio_init_struct.gpio_pins = GPIO_PINS_14 | GPIO_PINS_15;
gpio_init(GPIOD, &gpio_init_struct);
gpio_init_struct.gpio_pins = GPIO_PINS_5 | GPIO_PINS_6 | GPIO_PINS_9 | GPIO_PINS_10;
gpio_init(GPIOE, &gpio_init_struct);
gpio_pin_remap_config(TMR1_MUX_11, TRUE);
/* TMR2 keeps its default PA0/PA1 mapping; do NOT enable TMR2_MUX_10. */
gpio_pin_remap_config(TMR4_MUX, TRUE);
gpio_pin_remap_config(TMR9_MUX, TRUE);
}
static void motor_tmr_configuration(void)
{
tmr_output_config_type tmr_output_struct = {0};
//120 000 000Hz/4000/2 =15khz
tmr_base_init(TMR1, 4000-1, 2-1);
tmr_base_init(TMR2, 4000-1, 2-1);
tmr_base_init(TMR4, 4000-1, 2-1);
tmr_base_init(TMR9, 4000-1, 2-1);
tmr_cnt_dir_set(TMR1, TMR_COUNT_UP);
tmr_cnt_dir_set(TMR2, TMR_COUNT_UP);
tmr_cnt_dir_set(TMR4, TMR_COUNT_UP);
tmr_cnt_dir_set(TMR9, TMR_COUNT_UP);
tmr_output_default_para_init(&tmr_output_struct);
tmr_output_struct.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
tmr_output_struct.oc_output_state = TRUE;
tmr_output_struct.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
tmr_output_struct.oc_idle_state = TRUE;
tmr_output_struct.occ_output_state = FALSE;
tmr_output_struct.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
tmr_output_struct.occ_idle_state = FALSE;
tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_1, &tmr_output_struct);
tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_1, &tmr_output_struct);
tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_2, &tmr_output_struct);
tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_4, &tmr_output_struct);
tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_3, &tmr_output_struct);
tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_1, &tmr_output_struct);
tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_2, &tmr_output_struct);
tmr_output_default_para_init(&tmr_output_struct);
tmr_output_struct.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
tmr_output_struct.oc_output_state = FALSE;
tmr_output_struct.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
tmr_output_struct.oc_idle_state = FALSE;
tmr_output_struct.occ_output_state = TRUE;
tmr_output_struct.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
tmr_output_struct.occ_idle_state = TRUE;
tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_2, &tmr_output_struct);
tmr_output_default_para_init(&tmr_output_struct);
/* Only TMR1 (advanced timer) uses the main-output OEN gate. */
tmr_output_enable(TMR1, TRUE);
tmr_counter_enable(TMR1, TRUE);
tmr_counter_enable(TMR2, TRUE);
tmr_counter_enable(TMR4, TRUE);
tmr_counter_enable(TMR9, TRUE);
}
typedef struct {
int16_t l1_cnt;
int16_t l2_cnt;
int16_t l3_cnt;
int16_t l4_cnt;
}Encoder_Cnt_t;

volatile Encoder_Cnt_t encoder_cnt_t = {0};

int g_Encoder_M1_Now = 0;
int g_Encoder_M2_Now = 0;
int g_Encoder_M3_Now = 0;
int g_Encoder_M4_Now = 0;
void EXINT0_IRQHandler(void)
{
if(exint_flag_get(EXINT_LINE_0) != RESET) //中断触发
{
exint_flag_clear(EXINT_LINE_0); //清除LINE上的中断标志位
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_0) == RESET) { //这里判断检测到的是否是下降沿，A相电平为低，
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_1) == RESET) { //B相的电平如果是低，电机就是正转加1
encoder_cnt_t.l2_cnt++;
}
else {
encoder_cnt_t.l2_cnt--; //否则就是反转减1
}
} else {
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_1) == SET) { //B相电平如果为高，电机就是正转加1
encoder_cnt_t.l2_cnt++;
}
else {
encoder_cnt_t.l2_cnt--; //否则就是反转减1
}
}
}
}
void EXINT2_IRQHandler(void)
{
if(exint_flag_get(EXINT_LINE_2) != RESET)
{
exint_flag_clear(EXINT_LINE_2);
if (gpio_input_data_bit_read(GPIOA, GPIO_PINS_2) == RESET) {
if (gpio_input_data_bit_read(GPIOA, GPIO_PINS_3) == RESET) {
encoder_cnt_t.l1_cnt++;
}
else{
encoder_cnt_t.l1_cnt--;
}
} else {
if (gpio_input_data_bit_read(GPIOA, GPIO_PINS_3) == SET) {
encoder_cnt_t.l1_cnt++;
}
else{
encoder_cnt_t.l1_cnt--;
}
}
}
}
void EXINT9_5_IRQHandler(void)
{
if(exint_flag_get(EXINT_LINE_9) != RESET)
{
exint_flag_clear(EXINT_LINE_9);
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_9) == RESET) {
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_8) == RESET) {
encoder_cnt_t.l4_cnt++;
}
else {
encoder_cnt_t.l4_cnt--;
}
} else
{
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_8) == SET) {
encoder_cnt_t.l4_cnt++;
}
else {
encoder_cnt_t.l4_cnt--;
}
}
}
}
void EXINT15_10_IRQHandler(void)
{
if(exint_flag_get(EXINT_LINE_13) != RESET)
{
exint_flag_clear(EXINT_LINE_13);
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_13) == RESET) {
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_12) == RESET) {
encoder_cnt_t.l3_cnt++;
}
else {
encoder_cnt_t.l3_cnt--;
}
} else {
if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_12) == SET) {
encoder_cnt_t.l3_cnt++;
}
else {
encoder_cnt_t.l3_cnt--;
}
}
}
}
void Encoder_Update_Count(void)
{
#if 0
g_Encoder_M1_Now -= encoder_cnt_t.l1_cnt ;
encoder_cnt_t.l1_cnt =0;
g_Encoder_M2_Now += encoder_cnt_t.l2_cnt ;
encoder_cnt_t.l2_cnt =0;
g_Encoder_M3_Now += encoder_cnt_t.l3_cnt;
encoder_cnt_t.l3_cnt =0;
g_Encoder_M4_Now -= encoder_cnt_t.l4_cnt ;
encoder_cnt_t.l4_cnt =0;
#endif
#if 1
g_Encoder_M1_Now = encoder_cnt_t.l1_cnt ;
encoder_cnt_t.l1_cnt =0;
g_Encoder_M2_Now = encoder_cnt_t.l2_cnt ;
encoder_cnt_t.l2_cnt =0;
g_Encoder_M3_Now = encoder_cnt_t.l3_cnt;
encoder_cnt_t.l3_cnt =0;
g_Encoder_M4_Now = encoder_cnt_t.l4_cnt ;
encoder_cnt_t.l4_cnt =0;
#endif
}
void Encoder_Get_ALL(int* Encoder_all)
{
Encoder_all[0] = g_Encoder_M1_Now;
Encoder_all[1] = g_Encoder_M2_Now;
Encoder_all[2] = g_Encoder_M3_Now;
Encoder_all[3] = g_Encoder_M4_Now;
}
