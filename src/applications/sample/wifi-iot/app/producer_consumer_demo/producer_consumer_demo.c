/*
 * Copyright (c) 2026
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "ohos_init.h"
#include "cmsis_os2.h"

#define BUFFER_SIZE           5
#define STACK_SIZE            1024
#define PRODUCE_DELAY_TICKS   80
#define CONSUME_DELAY_TICKS   140
#define MONITOR_DELAY_TICKS   100
#define RUN_FOREVER           1

static int g_buffer[BUFFER_SIZE];
static uint32_t g_writePos = 0;
static uint32_t g_readPos = 0;
static int g_nextItem = 1;

static osSemaphoreId_t g_semEmpty = NULL;
static osSemaphoreId_t g_semFull = NULL;
static osSemaphoreId_t g_semMutex = NULL;

static const osSemaphoreAttr_t g_semEmptyAttr = {
    "sem_empty", 0, NULL, 0
};

static const osSemaphoreAttr_t g_semFullAttr = {
    "sem_full", 0, NULL, 0
};

static const osSemaphoreAttr_t g_semMutexAttr = {
    "sem_mutex", 0, NULL, 0
};

static void DeleteSemaphoreIfNeeded(osSemaphoreId_t *sem)
{
    if (sem != NULL && *sem != NULL) {
        (void)osSemaphoreDelete(*sem);
        *sem = NULL;
    }
}

static void PrintSemState(const char *tag)
{
    uint32_t emptyCount = osSemaphoreGetCount(g_semEmpty);
    uint32_t fullCount = osSemaphoreGetCount(g_semFull);
    printf("[%s] empty=%u full=%u\r\n", tag, emptyCount, fullCount);
}

static void ProducerThread(const char *arg)
{
    int item;

    (void)arg;
    while (RUN_FOREVER) {
        item = g_nextItem++;
        (void)osSemaphoreAcquire(g_semEmpty, osWaitForever);
        (void)osSemaphoreAcquire(g_semMutex, osWaitForever);

        g_buffer[g_writePos] = item;
        printf("[Producer] put item=%d at slot=%u\r\n", item, g_writePos);
        g_writePos = (g_writePos + 1) % BUFFER_SIZE;

        (void)osSemaphoreRelease(g_semMutex);
        (void)osSemaphoreRelease(g_semFull);
        PrintSemState("Producer");
        osDelay(PRODUCE_DELAY_TICKS);
    }
}

static void ConsumerThread(const char *arg)
{
    int item;
    uint32_t readSlot;

    (void)arg;
    while (RUN_FOREVER) {
        (void)osSemaphoreAcquire(g_semFull, osWaitForever);
        (void)osSemaphoreAcquire(g_semMutex, osWaitForever);

        readSlot = g_readPos;
        item = g_buffer[readSlot];
        g_readPos = (g_readPos + 1) % BUFFER_SIZE;

        printf("[Consumer] get item=%d from slot=%u\r\n", item, readSlot);

        (void)osSemaphoreRelease(g_semMutex);
        (void)osSemaphoreRelease(g_semEmpty);
        PrintSemState("Consumer");
        osDelay(CONSUME_DELAY_TICKS);
    }
}

static void MonitorThread(const char *arg)
{
    (void)arg;
    while (RUN_FOREVER) {
        osDelay(MONITOR_DELAY_TICKS);
        printf("[Monitor] sem_empty=%u, sem_full=%u\r\n",
            osSemaphoreGetCount(g_semEmpty),
            osSemaphoreGetCount(g_semFull));
    }
}

static void StartThread(const char *name, osThreadFunc_t threadFunc)
{
    osThreadAttr_t attr;

    (void)memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.stack_size = STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew(threadFunc, NULL, &attr) == NULL) {
        printf("[%s] osThreadNew failed\n", name);
    }
}

static void ProducerConsumerDemoEntry(void)
{
    g_semEmpty = osSemaphoreNew(BUFFER_SIZE, BUFFER_SIZE, &g_semEmptyAttr);
    g_semFull = osSemaphoreNew(BUFFER_SIZE, 0, &g_semFullAttr);
    g_semMutex = osSemaphoreNew(1, 1, &g_semMutexAttr);

    if (g_semEmpty == NULL || g_semFull == NULL || g_semMutex == NULL) {
        printf("[ProducerConsumerDemo] semaphore create failed\n");
        DeleteSemaphoreIfNeeded(&g_semEmpty);
        DeleteSemaphoreIfNeeded(&g_semFull);
        DeleteSemaphoreIfNeeded(&g_semMutex);
        return;
    }

    printf("[ProducerConsumerDemo] semaphores created: sem_empty, sem_full, sem_mutex\n");
    PrintSemState("Init");

    StartThread("ProducerThread", (osThreadFunc_t)ProducerThread);
    StartThread("ConsumerThread", (osThreadFunc_t)ConsumerThread);
    StartThread("MonitorThread", (osThreadFunc_t)MonitorThread);
}

APP_FEATURE_INIT(ProducerConsumerDemoEntry);
