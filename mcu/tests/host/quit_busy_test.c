/* Quitting while the menu's save state check (25 times a second) or the background
 * save has the game: it waits instead of failing, also when they end in between. */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
static void AtLock(void);
#undef portENTER_CRITICAL
#define portENTER_CRITICAL(p) (AtLock(), pthread_mutex_lock(p))
#include "cart_link.h"
static bool NativeCommandHook(uint8_t Command, uint16_t Conf, uint8_t High, CartLinkResponse_t *R);
static void NativeWritePsramHook(uint32_t A, const uint8_t *D) { (void)A; (void)D; }
static bool NativeReadBlockHook(uint8_t *D) { (void)D; return false; }
#define NATIVE_TEST_SLOT_HOOKS
#define NATIVE_TEST_TASK_CLOCK
#define main native_fixture_main
#include "native_state_test.c"
#undef main

static pthread_mutex_t Gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t Changed = PTHREAD_COND_INITIALIZER;
static pthread_t Checker;
static _Thread_local bool IsChecker;
static bool InCheck, Go, Quitting, Stopped;
static unsigned Waits, Locks, EndAtWait, EndAtLock;

static bool NativeCommandHook(uint8_t Command, uint16_t Conf, uint8_t High, CartLinkResponse_t *R)
{
    (void)Conf; (void)High; (void)R;
    if (Command == kVirtualCommandStop) Stopped = true;
    if (!IsChecker) return false;
    assert(Command == 12);
    pthread_mutex_lock(&Gate); InCheck = true; pthread_cond_broadcast(&Changed);
    while (!Go) pthread_cond_wait(&Changed, &Gate);
    pthread_mutex_unlock(&Gate);
    return false;
}
static void EndCheck(void)
{
    pthread_mutex_lock(&Gate); Go = true; pthread_cond_broadcast(&Changed); pthread_mutex_unlock(&Gate);
    assert(!pthread_join(Checker, NULL));
    InCheck = false;
}
static void AtLock(void)
{
    if (IsChecker || !Quitting || !InCheck) return;
    if (++Locks == EndAtLock) EndCheck();
}
void vTaskDelay(TickType_t T) { (void)T; if (Quitting && InCheck && ++Waits == EndAtWait) { assert(!Stopped); EndCheck(); } }
TickType_t xTaskGetTickCount(void) { return 0; }
static void *Check(void *Unused)
{
    (void)Unused;
    IsChecker = true;
    bool Supported, Uncertain; uint8_t Mask; uint32_t Session;
    assert(VirtualCart_NativeSlotInfo(&Supported, &Mask, &Uncertain, &Session) == ESP_OK && Supported);
    return NULL;
}
static void Quit(unsigned AtWait, unsigned AtLockNumber)
{
    Active = true; ActiveInfo.Mapper.Kind = kCartMapper_Mbc5;
    Go = Stopped = Quitting = false; Waits = Locks = 0; EndAtWait = AtWait; EndAtLock = AtLockNumber;
    assert(!pthread_create(&Checker, NULL, Check, NULL));
    pthread_mutex_lock(&Gate); while (!InCheck) pthread_cond_wait(&Changed, &Gate); pthread_mutex_unlock(&Gate);
    Quitting = true;
    assert(VirtualCart_Stop() == ESP_OK && Stopped && !Active && !Running && !InCheck);
}
int main(void)
{
    Quit(3, 0);   /* the check takes a while */
    Quit(0, 2);   /* it ends just after the quit found the game busy */
    /* A load or a state action is still not waited for. */
    Active = true; Quitting = false;
    assert(SetLoadRequested(true) && VirtualCart_Stop() == ESP_ERR_INVALID_STATE && SetLoadRequested(false));
    assert(SetRunning(true) && VirtualCart_Stop() == ESP_ERR_INVALID_STATE && SetRunning(false));
    puts("quit while busy: ok");
    return 0;
}
