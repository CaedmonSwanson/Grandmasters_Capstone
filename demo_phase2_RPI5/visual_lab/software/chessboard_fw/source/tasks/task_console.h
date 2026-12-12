/**
 * @file task_console.h
 * @brief Line-based bring-up commands on the J101 debug UART (115200 8N1).
 *        Type 'h'. Commands are forwarded to task_bringup.
 */
#ifndef TASK_CONSOLE_H
#define TASK_CONSOLE_H

void task_console_start(void);

#endif /* TASK_CONSOLE_H */
