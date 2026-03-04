#include "corobus.h"

#include "libcoro.h"
#include "rlist.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include <stdio.h>

#define MAX_CHANNELS 32

struct data_vector {
	unsigned *data;
	size_t size;
	size_t capacity;
};

#if 1 /* Uncomment this if want to use */

/** Append @a count messages in @a data to the end of the vector. */
static void
data_vector_append_many(struct data_vector *vector,
	const unsigned *data, size_t count)
{
	if (vector->size + count > vector->capacity) {
		if (vector->capacity == 0)
			vector->capacity = 4;
		else
			vector->capacity *= 2;
		if (vector->capacity < vector->size + count)
			vector->capacity = vector->size + count;
		vector->data = realloc(vector->data,
			sizeof(vector->data[0]) * vector->capacity);
	}
	memcpy(&vector->data[vector->size], data, sizeof(data[0]) * count);
	vector->size += count;
}

/** Append a single message to the vector. */
static void
data_vector_append(struct data_vector *vector, unsigned data)
{
	data_vector_append_many(vector, &data, 1);
}

/** Pop @a count of messages into @a data from the head of the vector. */
static void
data_vector_pop_first_many(struct data_vector *vector, unsigned *data, size_t count)
{
	assert(count <= vector->size);
	memcpy(data, vector->data, sizeof(data[0]) * count);
	vector->size -= count;
	memmove(vector->data, &vector->data[count], vector->size * sizeof(vector->data[0]));
}

/** Pop a single message from the head of the vector. */
static unsigned
data_vector_pop_first(struct data_vector *vector)
{
	unsigned data = 0;
	data_vector_pop_first_many(vector, &data, 1);
	return data;
}

#endif

/**
 * One coroutine waiting to be woken up in a list of other
 * suspended coros.
 */
struct wakeup_entry {
	struct rlist base;
	struct coro *coro;
};

/** A queue of suspended coros waiting to be woken up. */
struct wakeup_queue {
	struct rlist coros;
};

#if 1 /* Uncomment this if want to use */

/** Suspend the current coroutine until it is woken up. */
static void
wakeup_queue_suspend_this(struct wakeup_queue *queue)
{
	struct wakeup_entry entry;
	entry.coro = coro_this();
	rlist_add_tail_entry(&queue->coros, &entry, base);
	coro_suspend();
	rlist_del_entry(&entry, base);
}

/** Wakeup the first coroutine in the queue. */
static void
wakeup_queue_wakeup_first(struct wakeup_queue *queue)
{
	if (rlist_empty(&queue->coros))
		return;
	struct wakeup_entry *entry = rlist_first_entry(&queue->coros,
		struct wakeup_entry, base);
	coro_wakeup(entry->coro);
}

#endif

struct coro_bus_channel {
	/** Channel max capacity. */
	size_t size_limit;
	/** Coroutines waiting until the channel is not full. */
	struct wakeup_queue send_queue;
	/** Coroutines waiting until the channel is not empty. */
	struct wakeup_queue recv_queue;
	/** Message queue. */
	struct data_vector data;
};

struct coro_bus {
	struct coro_bus_channel *channels[32];
	int channel_count;
	size_t mask;
};

static enum coro_bus_error_code global_error = CORO_BUS_ERR_NONE;

enum coro_bus_error_code
coro_bus_errno(void)
{
	return global_error;
}

void
coro_bus_errno_set(enum coro_bus_error_code err)
{
	global_error = err;
}

struct coro_bus *
coro_bus_new(void)
{
	struct coro_bus* bus = calloc(1, sizeof(struct coro_bus));
	bus->channel_count = 0;
	bus->mask = 0;

	return bus;
}

void
coro_bus_delete(struct coro_bus *bus)
{
	 for(int i = 0; i < 32; i++) {
        if(bus->mask & (1ULL << i)) {
            free(bus->channels[i]);
        }
    }
    free(bus);
}

int find_free_index(struct coro_bus *bus){
	for(size_t i = 0; i < sizeof(bus->mask) * 8; i++){
		if((bus->mask & (1ULL << i)) == 0) return i;
	}
	return -1;
}

int
coro_bus_channel_open(struct coro_bus *bus, size_t size_limit)
{
	int idx = find_free_index(bus);

	bus->channels[idx] = calloc(1, sizeof(struct coro_bus_channel));
	bus->channels[idx]->size_limit = size_limit;
	bus->mask |= (1ULL << idx);

	rlist_create(&bus->channels[idx]->send_queue.coros);
    rlist_create(&bus->channels[idx]->recv_queue.coros);
	
	return idx;
}

void
coro_bus_channel_close(struct coro_bus *bus, int channel)
{
    if((bus->mask & (1ULL << channel)) == 0) return;

	bus->mask &= ~(1ULL << channel);
    
    struct coro_bus_channel *ch = bus->channels[channel];
    
    while (!rlist_empty(&ch->send_queue.coros)) 
	{
        struct wakeup_entry *entry = rlist_first_entry(
			&ch->send_queue.coros,
            struct wakeup_entry, 
			base
		);
        coro_wakeup(entry->coro);
        coro_yield();
    }
    
    while (!rlist_empty(&ch->recv_queue.coros)) 
	{
        struct wakeup_entry *entry = rlist_first_entry(
			&ch->recv_queue.coros,
            struct wakeup_entry, 
			base
		);
        coro_wakeup(entry->coro);
        coro_yield();
    }
    
    free(ch);
    bus->channels[channel] = NULL;
    
}

int
coro_bus_send(struct coro_bus *bus, int channel, unsigned data)
{
	while(true)
	{
		int err = coro_bus_try_send(bus, channel, data);

		if(err == -1)
		{
			if(coro_bus_errno() == CORO_BUS_ERR_WOULD_BLOCK)
			{
				wakeup_queue_suspend_this(&bus->channels[channel]->send_queue);
				continue;
			}
			
			return -1;
		}

        wakeup_queue_wakeup_first(&bus->channels[channel]->send_queue);
        
		return 0;
	}

	return 0;
}

int
coro_bus_try_send(struct coro_bus *bus, int channel, unsigned data)
{
	if((bus->mask & (1ULL << channel)) == 0 || bus->channels[channel] == NULL){
		coro_bus_errno_set(CORO_BUS_ERR_NO_CHANNEL);
		return -1;	
	}

	if(bus->channels[channel]->data.size >= bus->channels[channel]->size_limit){
		coro_bus_errno_set(CORO_BUS_ERR_WOULD_BLOCK);
		return -1;
	} 

	if(bus->channels[channel]->data.size < bus->channels[channel]->size_limit){
		data_vector_append(&bus->channels[channel]->data, data);
		wakeup_queue_wakeup_first(&bus->channels[channel]->recv_queue);
	}
	
	
	return 0;
}

int
coro_bus_recv(struct coro_bus *bus, int channel, unsigned *data)
{
	while(true)
	{
		int err = coro_bus_try_recv(bus, channel, data);

		if(err == -1) 
		{
			if(coro_bus_errno() == CORO_BUS_ERR_WOULD_BLOCK)
			{
				wakeup_queue_suspend_this(&bus->channels[channel]->recv_queue);
				continue;
			}
			
			return -1;
		}

        wakeup_queue_wakeup_first(&bus->channels[channel]->recv_queue);	
        
		return 0;
	}

	return 0;
}

int
coro_bus_try_recv(struct coro_bus *bus, int channel, unsigned *data)
{
	if((bus->mask & (1ULL << channel)) == 0){
		coro_bus_errno_set(CORO_BUS_ERR_NO_CHANNEL);
		return -1;	
	}

	if(bus->channels[channel]->data.size == 0){
		coro_bus_errno_set(CORO_BUS_ERR_WOULD_BLOCK);
		return -1;
	}

	*data = data_vector_pop_first(&bus->channels[channel]->data);
	wakeup_queue_wakeup_first(&bus->channels[channel]->send_queue);

	return 0;
}


#if NEED_BROADCAST

int
coro_bus_broadcast(struct coro_bus *bus, unsigned data)
{
	/* IMPLEMENT THIS FUNCTION */
	(void)bus;
	(void)data;
	coro_bus_errno_set(CORO_BUS_ERR_NOT_IMPLEMENTED);
	return -1;
}

int
coro_bus_try_broadcast(struct coro_bus *bus, unsigned data)
{
	/* IMPLEMENT THIS FUNCTION */
	(void)bus;
	(void)data;
	coro_bus_errno_set(CORO_BUS_ERR_NOT_IMPLEMENTED);
	return -1;
}

#endif

#if NEED_BATCH

int
coro_bus_send_v(struct coro_bus *bus, int channel, const unsigned *data, unsigned count)
{
	/* IMPLEMENT THIS FUNCTION */
	(void)bus;
	(void)channel;
	(void)data;
	(void)count;
	coro_bus_errno_set(CORO_BUS_ERR_NOT_IMPLEMENTED);
	return -1;
}

int
coro_bus_try_send_v(struct coro_bus *bus, int channel, const unsigned *data, unsigned count)
{
	/* IMPLEMENT THIS FUNCTION */
	(void)bus;
	(void)channel;
	(void)data;
	(void)count;
	coro_bus_errno_set(CORO_BUS_ERR_NOT_IMPLEMENTED);
	return -1;
}

int
coro_bus_recv_v(struct coro_bus *bus, int channel, unsigned *data, unsigned capacity)
{
	/* IMPLEMENT THIS FUNCTION */
	(void)bus;
	(void)channel;
	(void)data;
	(void)capacity;
	coro_bus_errno_set(CORO_BUS_ERR_NOT_IMPLEMENTED);
	return -1;
}

int
coro_bus_try_recv_v(struct coro_bus *bus, int channel, unsigned *data, unsigned capacity)
{
	/* IMPLEMENT THIS FUNCTION */
	(void)bus;
	(void)channel;
	(void)data;
	(void)capacity;
	coro_bus_errno_set(CORO_BUS_ERR_NOT_IMPLEMENTED);
	return -1;
}

#endif
