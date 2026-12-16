#pragma once
typedef int pthread_t; typedef int pthread_attr_t; typedef int pthread_mutex_t; typedef int pthread_cond_t;
#define PTHREAD_MUTEX_INITIALIZER 0
#define pthread_mutex_init(a,b) 0
#define pthread_mutex_lock(a) 0
#define pthread_mutex_unlock(a) 0
#define pthread_cond_init(a,b) 0
#define pthread_cond_signal(a) 0
#define pthread_cond_broadcast(a) 0
#define pthread_cond_wait(a,b) 0
#define pthread_join(a,b) 0
