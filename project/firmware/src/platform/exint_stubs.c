/*
 * exint_stubs.c - 四路编码器 EXINT 强符号占位（01）
 *
 * 01 只负责资源归属与向量唯一性：四个 EXINT 处理函数必须各有一个强符号
 * 定义（startup_at32f403a_407.s 中为弱默认）。NVIC 未使能，01 固件中这些
 * 处理函数不会被触发。
 *
 * 02（wheel-motion）将用真实编码器 ISR 替换本文件实现：读 B 相、32 位
 * 有符号计数、短临界区读清零，并启用 EXINT 外设与 NVIC（优先级 1）。
 * 计数器数组保留为台架 4x4 单轮矩阵的初始观测点。
 */
#include <stdint.h>

volatile uint32_t g_exint_stub_counts[4]; /* M1..M4 占位计数（02 替换） */

void EXINT0_IRQHandler(void)
{
    g_exint_stub_counts[0]++;
}

void EXINT2_IRQHandler(void)
{
    g_exint_stub_counts[1]++;
}

void EXINT9_5_IRQHandler(void)
{
    g_exint_stub_counts[2]++;
}

void EXINT15_10_IRQHandler(void)
{
    g_exint_stub_counts[3]++;
}
