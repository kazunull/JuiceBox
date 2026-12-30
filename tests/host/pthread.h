#pragma once
/* Nur PC-Tests: pthread auf Windows. */
#include <windows.h>
#include <process.h>
#include <stdlib.h>
typedef HANDLE pthread_t;
typedef SRWLOCK pthread_mutex_t;
typedef CONDITION_VARIABLE pthread_cond_t;
typedef size_t pthread_attr_t;
#define PTHREAD_MUTEX_INITIALIZER SRWLOCK_INIT
#define pthread_mutex_init(m,a) InitializeSRWLock(m)
#define pthread_mutex_lock(m) AcquireSRWLockExclusive(m)
#define pthread_mutex_unlock(m) ReleaseSRWLockExclusive(m)
#define pthread_mutex_destroy(m) ((void)0)
#define pthread_cond_init(c,a) InitializeConditionVariable(c)
#define pthread_cond_broadcast(c) WakeAllConditionVariable(c)
#define pthread_cond_signal(c) WakeConditionVariable(c)
#define pthread_cond_wait(c,m) SleepConditionVariableSRW(c,m,INFINITE,0)
#define pthread_cond_destroy(c) ((void)0)
#define pthread_attr_init(a) (*(a)=0)
#define pthread_attr_setstacksize(a,n) (*(a)=(n))
#define pthread_attr_destroy(a) ((void)0)
#define pthread_detach(t) CloseHandle(t)
typedef struct { void *(*fn)(void *); void *arg; } HostThread;
static inline unsigned __stdcall host_thread(void *p) { HostThread t = *(HostThread *)p; free(p); t.fn(t.arg); return 0; }
static inline int pthread_create(pthread_t *out, const pthread_attr_t *a, void *(*fn)(void *), void *arg)
{
    HostThread *t = malloc(sizeof(*t));
    *t = (HostThread){ fn, arg };
    *out = (HANDLE)_beginthreadex(NULL, a ? (unsigned)*a : 0, host_thread, t, 0, NULL);
    return *out ? 0 : -1;
}
static inline int pthread_join(pthread_t t, void **r) { (void)r; WaitForSingleObject(t, INFINITE); CloseHandle(t); return 0; }
