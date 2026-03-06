#include "thread_pool.h"
#include <pthread.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>

struct thread_task {
	thread_task_f function;
	void *arg;

	/* PUT HERE OTHER MEMBERS */
	pthread_mutex_t mtx;
	pthread_cond_t  cv;

	atomic_bool pushed;
	atomic_bool running;
	atomic_bool finished;
	atomic_bool joined;
	atomic_bool detached;

	void *result;

	struct thread_task* next;
};

struct thread_pool {
	pthread_t *threads;

	/* PUT HERE OTHER MEMBERS */
	pthread_mutex_t mtx;
	pthread_cond_t  cv;

	atomic_int max_threads_count;
	atomic_int active_threads_count;
	atomic_int ready_threads_count;

	struct thread_task* task_list;
	struct thread_task* last_task;
	atomic_int tasks_count;

	atomic_bool is_deleting;

	struct thread_task* detached_tasks;
};

void *thread_pool_worker(void *arg){
	struct thread_pool *pool = (struct thread_pool *)arg;

	while(true) {
		pthread_mutex_lock(&pool->mtx);
		pool->ready_threads_count++;

		while(pool->task_list == NULL && !pool->is_deleting) {
			pthread_cond_wait(&pool->cv, &pool->mtx);
		}

		pool->ready_threads_count--;

		if(pool->is_deleting) {
			pthread_mutex_unlock(&pool->mtx);
			break;
		}

		while(pool->detached_tasks){
			struct thread_task *deltask = pool->detached_tasks;
			pool->detached_tasks = pool->detached_tasks->next;

			pthread_mutex_destroy(&deltask->mtx);
			pthread_cond_destroy(&deltask->cv);
			free(deltask);
		}

		struct thread_task *task = pool->task_list;
		pool->task_list = task->next;
		
		if(pool->task_list == NULL) {
			pool->last_task = NULL;
		}
		
		// Mark task as running
		pthread_mutex_lock(&task->mtx);
		task->running = true;
		task->next = NULL;
		pthread_mutex_unlock(&task->mtx);
		pthread_mutex_unlock(&pool->mtx);

		// Execute task
		task->result = task->function(task->arg);

		pthread_mutex_lock(&task->mtx);
		task->running = false;
		task->finished = true;

		pthread_mutex_lock(&pool->mtx);
		pool->tasks_count--;

		if(task->detached){
			if(pool->detached_tasks == NULL) {
				pool->detached_tasks = task;
			} else {
				pool->detached_tasks->next = task;
			}
		}

		pthread_mutex_unlock(&pool->mtx);
		
		pthread_cond_broadcast(&task->cv);
		pthread_mutex_unlock(&task->mtx);
	}

	return NULL;
}

int
thread_pool_new(int max_thread_count, struct thread_pool **pool)
{
	/* IMPLEMENT THIS FUNCTION */
	if(max_thread_count <= 0) return TPOOL_ERR_INVALID_ARGUMENT;
	if(max_thread_count > TPOOL_MAX_THREADS) return TPOOL_ERR_INVALID_ARGUMENT;

	(*pool) = (struct thread_pool *)malloc(sizeof(struct thread_pool));
	(*pool)->threads = (pthread_t *)malloc(sizeof(pthread_t) * max_thread_count);
	(*pool)->max_threads_count = max_thread_count;
	(*pool)->active_threads_count = 0;
	(*pool)->is_deleting = false;
	(*pool)->tasks_count = 0;
	(*pool)->task_list = NULL;
	(*pool)->last_task = NULL;
	(*pool)->detached_tasks = NULL;
	(*pool)->ready_threads_count = 0;
	pthread_mutex_init(&(*pool)->mtx, NULL);
	pthread_cond_init(&(*pool)->cv, NULL);
	
	return 0;
}

int
thread_pool_thread_count(const struct thread_pool *pool)
{
	/* IMPLEMENT THIS FUNCTION */
	return pool->active_threads_count;
}


int
thread_pool_delete(struct thread_pool *pool)
{
	/* IMPLEMENT THIS FUNCTION */
	pthread_mutex_lock(&pool->mtx);

	

	if(pool->tasks_count > 0) {
		pthread_mutex_unlock(&pool->mtx);
		return TPOOL_ERR_HAS_TASKS;
	}
	

	pool->is_deleting = true;
	
	pthread_cond_broadcast(&pool->cv);
	pthread_mutex_unlock(&pool->mtx);

	for(int i = 0; i < pool->active_threads_count; i++){
		pthread_join(pool->threads[i], NULL);
	}

	pthread_mutex_destroy(&pool->mtx);
	pthread_cond_destroy(&pool->cv);
	free(pool->threads);
	free(pool);

	return 0;
}
int
thread_pool_push_task(struct thread_pool *pool, struct thread_task *task)
{
	/* IMPLEMENT THIS FUNCTION */
	pthread_mutex_lock(&pool->mtx);

	if(pool->tasks_count >= TPOOL_MAX_TASKS) { 
		pthread_mutex_unlock(&pool->mtx); 
		return TPOOL_ERR_TOO_MANY_TASKS; 
	}
	if(pool->is_deleting) { 
		pthread_mutex_unlock(&pool->mtx); 
		return 0; 
	}

	pool->tasks_count++;

	task->pushed = true;
	task->finished = false;
	task->running = false;
	task->joined = false;
	task->result = NULL;
	task->next = NULL;

	if(pool->task_list == NULL) {
		pool->task_list = task;
		pool->last_task = task;
	} else {
		pool->last_task->next = task;
		pool->last_task = task;
	}

	

	// Create a new thread if we haven't reached the limit and no thread is waiting
	if(pool->active_threads_count < pool->max_threads_count && pool->ready_threads_count == 0) {
		pthread_create(&pool->threads[pool->active_threads_count], NULL, thread_pool_worker, pool);
		pool->active_threads_count++;
	} 

	pthread_cond_signal(&pool->cv);
	pthread_mutex_unlock(&pool->mtx);
	
	return 0;
}

int
thread_task_new(struct thread_task **task, thread_task_f function, void *arg)
{
	/* IMPLEMENT THIS FUNCTION */
	(*task) = (struct thread_task *)malloc(sizeof(struct thread_task));
	(*task)->function = function;
	(*task)->arg = arg;
	(*task)->pushed = false;
	(*task)->running = false;
	(*task)->finished = false;
	(*task)->next = NULL;
	(*task)->result = NULL;
	(*task)->joined = false;
	(*task)->detached = false;
	pthread_mutex_init(&(*task)->mtx, NULL);
	pthread_cond_init(&(*task)->cv, NULL);
	return 0;
}

bool
thread_task_is_finished(const struct thread_task *task)
{
	/* IMPLEMENT THIS FUNCTION */
	return task->finished;
}

bool
thread_task_is_running(const struct thread_task *task)
{
	/* IMPLEMENT THIS FUNCTION */
	return task->running;
}

int
thread_task_join(struct thread_task *task, void **result)
{
	/* IMPLEMENT THIS FUNCTION */
	pthread_mutex_lock(&task->mtx);

	if(task->detached) { pthread_mutex_unlock(&task->mtx); return 0; }

	if(!task->pushed) {
		pthread_mutex_unlock(&task->mtx);
		return TPOOL_ERR_TASK_NOT_PUSHED;
	}

	while(!task->finished){
		pthread_cond_wait(&task->cv, &task->mtx);
	}

	*result = task->result;
	task->joined = true;
	pthread_mutex_unlock(&task->mtx);
	return 0;
}

#if NEED_TIMED_JOIN

int
thread_task_timed_join(struct thread_task *task, double timeout, void **result)
{
	/* IMPLEMENT THIS FUNCTION */
	pthread_mutex_lock(&task->mtx);
	if(task->detached) { pthread_mutex_unlock(&task->mtx); return 0; }
	if(!task->pushed) { pthread_mutex_unlock(&task->mtx); return TPOOL_ERR_TASK_NOT_PUSHED; }

	while(!task->finished){
		struct timespec tm;
		clock_gettime(CLOCK_REALTIME, &tm);
		tm.tv_sec += timeout;
		tm.tv_nsec += (timeout - (uint64_t)timeout) * 1000000000;
		if(tm.tv_nsec >= 1000000000) {
			tm.tv_sec++;
			tm.tv_nsec -= 1000000000;
		}
		if(pthread_cond_timedwait(&task->cv, &task->mtx, &tm) != 0){
			pthread_mutex_unlock(&task->mtx);
			return TPOOL_ERR_TIMEOUT;
		}
	}

	*result = task->result;
	task->joined = true;
	pthread_mutex_unlock(&task->mtx);
	return 0;
}

#endif



int
thread_task_delete(struct thread_task *task)
{
	/* IMPLEMENT THIS FUNCTION */
	pthread_mutex_lock(&task->mtx);

	if(task->joined || !task->pushed){
		pthread_mutex_unlock(&task->mtx);
		pthread_mutex_destroy(&task->mtx);
		pthread_cond_destroy(&task->cv);
		free(task);
		return 0;
	}

	if(!task->joined && task->pushed){
		pthread_mutex_unlock(&task->mtx);
		return TPOOL_ERR_TASK_IN_POOL;
	}

	
	pthread_mutex_unlock(&task->mtx);
	return TPOOL_ERR_TASK_IN_POOL;
}

#if NEED_DETACH

int
thread_task_detach(struct thread_task *task)
{
	/* IMPLEMENT THIS FUNCTION */
	if(task == NULL) return 0;

	pthread_mutex_lock(&task->mtx);

	if(!task->pushed) { pthread_mutex_unlock(&task->mtx); return TPOOL_ERR_TASK_NOT_PUSHED; }

	task->detached = true;
	pthread_mutex_unlock(&task->mtx);

	if(task->finished) 
	{
		pthread_mutex_destroy(&task->mtx);
		pthread_cond_destroy(&task->cv);
		free(task);
		return 0; 
	}

	return 0;
}

#endif
