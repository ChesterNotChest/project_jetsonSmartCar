#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "platform/calibration_persist.h"
#include "platform/flash_store.h"
#include "motion/motion_control.h"

static uint8_t memory[4096];
static motion_wheel_state_t wheels[4];
uint32_t LOS_IntLock(void) { return 0; }
void LOS_IntRestore(uint32_t state) { (void)state; }
void motion_get_wheel_state(motion_wheel_state_t out[4]) { memcpy(out,wheels,sizeof(wheels)); }
static int read_memory(uint32_t offset, void *out, size_t size)
{ assert(offset+size<=4096); memcpy(out,memory+offset,size); return 0; }
static int erase_memory(uint32_t page)
{ assert(page<2); memset(memory+page*2048,255,2048); return 0; }
static int program_memory(uint32_t offset, uint32_t word)
{ assert(offset+4<=4096); memcpy(memory+offset,&word,4); return 0; }
void flash_store_at32_init(void)
{
    const flash_store_backend_t io = {read_memory,erase_memory,program_memory};
    flash_store_init(&io);
}

int main(void)
{
    calibration_result_t result;
    calibration_state_t state;
    memset(memory,255,sizeof(memory));
    calibration_init();
    assert(route_car_calibration_restore()==0);
    assert(calibration_persist_command("SAVE",&result)==-1);
    assert(strcmp(result.error_code,"NOT_CALIBRATED")==0);
    calibration_get_state(&state);
    state.version=2; state.complete=1; state.calibrated=1;
    state.verified_mask=15; state.counts_per_m[0]=7000;
    state.test.state=CAL_TEST_STATE_COMPLETED;
    assert(calibration_import_state(&state)==0);
    wheels[0].pwm_out=200;
    assert(calibration_persist_command("SAVE",&result)==-1 && strcmp(result.error_code,"BUSY")==0);
    wheels[0].pwm_out=0;
    assert(calibration_persist_command("SAVE",&result)==0 && strcmp(result.payload,"1|1")==0);
    assert(calibration_persist_command("SAVE",&result)==0 && calibration_persist_generation()==1);
    calibration_init();
    assert(route_car_calibration_restore()==0);
    calibration_get_state(&state);
    assert(state.calibrated==1 && state.version==2 && state.counts_per_m[0]==7000);
    assert(state.verified_mask==15 && state.test.state==CAL_TEST_STATE_IDLE);
    assert(calibration_persist_command("DIAG",&result)==0 && result.ok);
    assert(strstr(result.payload,"|2|1|1|15|NONE")!=NULL);
    assert(calibration_persist_command("DEFAULTS",&result)==0 && strcmp(result.action_name,"DEFAULTS")==0);
    calibration_get_state(&state); assert(state.calibrated==0 && state.version==0);
    assert(calibration_persist_command("LOAD",&result)==0);
    calibration_get_state(&state); assert(state.calibrated==1 && state.version==2);
    memory[24]^=1;
    assert(calibration_persist_command("LOAD",&result)==-1);
    calibration_get_state(&state); assert(state.version==2);
    puts("PASS calibration persistence: boot restore, save guards, generation, RAM defaults, explicit reload, corrupt Flash preserves RAM");
    return 0;
}
