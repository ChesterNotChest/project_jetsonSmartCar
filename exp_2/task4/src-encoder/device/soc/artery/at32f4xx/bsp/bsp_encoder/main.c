void bsptask(void )
{
printf("motor start \n");
encoder_init();
motor_init();
int Encoder_All_Now[MAX_MOTOR] = {0};
tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_1,2500); //通过占空比驱动电机1转动
tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_2,2500); //通过占空比驱动电机2转动
tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, 2500); //通过占空比驱动电机3转动
tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_1, 2500); //通过占空比驱动电机4转动
while(1)
{
osDelay(1000);
Encoder_Update_Count();
Encoder_Get_ALL(Encoder_All_Now);
//56为电机减速比，11为电机PPR值
printf("1:%d,:%d,3:%d,4:%d \n",Encoder_All_Now[0]/(56*11),Encoder_All_Now[1]/(56*11),Encoder_All_Now[2]/(56*11),Encoder_All_Now[3]/(56*11));
}
}
void User_main_task_create(void)
{
osThreadAttr_t attr;
attr.name = "at32_recv_task";
attr.attr_bits = 0U;
attr.cb_mem = NULL;
attr.cb_size = 0U;
attr.stack_mem = NULL;
attr.stack_size = 1024*20; //堆栈大小调大一点
attr.priority = osPriorityBelowNormal + 6;
if (osThreadNew((osThreadFunc_t)bsptask, NULL, &attr) == NULL) {
printf(" User_main_task_create create at32_recv_task: NG\n");
} else {
printf(" User_main_task_create create at32_recv_task: OK\n");
}
}
APP_FEATURE_INIT(User_main_task_create);
