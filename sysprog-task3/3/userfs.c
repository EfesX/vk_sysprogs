#include "userfs.h"
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>

enum {
	BLOCK_SIZE = 512,
	MAX_FILE_SIZE = 1024 * 1024 * 100,
};

/** Global error code. Set from any function on any error. */
static enum ufs_error_code ufs_error_code = UFS_ERR_NO_ERR;

struct block {
	/** Block memory. */
	char *memory;
	/** How many bytes are occupied. */
	int occupied;
	/** Next block in the file. */
	struct block *next;
	/** Previous block in the file. */
	struct block *prev;

	/* PUT HERE OTHER MEMBERS */
};

struct file {
	/** Double-linked list of file blocks. */
	struct block *block_list;
	/**
	 * Last block in the list above for fast access to the end
	 * of file.
	 */
	struct block *last_block;
	/** How many file descriptors are opened on the file. */
	int refs;
	/** File name. */
	char *name;
	/** Files are stored in a double-linked list. */
	struct file *next;
	struct file *prev;

	/* PUT HERE OTHER MEMBERS */
	size_t filesize;
	bool is_ghost;
};

/** List of all files. */
static struct file *file_list = NULL;

struct filedesc {
	struct file *file;

	/* PUT HERE OTHER MEMBERS */
	int flags;
	size_t offset;
};

/**
 * An array of file descriptors. When a file descriptor is
 * created, its pointer drops here. When a file descriptor is
 * closed, its place in this array is set to NULL and can be
 * taken by next ufs_open() call.
 */
static struct filedesc **file_descriptors = NULL;
static int file_descriptor_count = 0;
static int file_descriptor_capacity = 0;

enum ufs_error_code
ufs_errno()
{
	return ufs_error_code;
}

static int get_fd_index(void)
{
	int idx = -1;

	for(int i = 0; i < file_descriptor_count; i++){
		if(file_descriptors[i] == NULL){
			idx = i;
			break;
		}
	}
	
	if(idx != -1) return idx;

	int new_capacity = file_descriptor_capacity + 1;

	struct filedesc **new_descriptors = (struct filedesc**)realloc(file_descriptors, new_capacity * sizeof(struct filedesc*));
	if( new_descriptors == NULL ) { ufs_error_code = UFS_ERR_NO_MEM; return -1; }

	file_descriptors = new_descriptors;
	file_descriptor_capacity = new_capacity;

	idx = file_descriptor_count;

	file_descriptor_count++;

	return idx;
}

size_t ufs_size(int fd){
	return file_descriptors[fd]->file->filesize;
}

int
ufs_open(const char *filename, int flags)
{
	struct file *pfile = file_list;

	while (pfile)
	{
		if(strcmp(pfile->name, filename) == 0 && !pfile->is_ghost) break;
		pfile = pfile->next;
	}

	if(pfile == NULL)
	{
		if(flags & UFS_CREATE)
		{
			pfile = (struct file*) malloc(sizeof(struct file));
			if(pfile == NULL)
			{
				ufs_error_code = UFS_ERR_NO_MEM;
				return -1;
			}

			pfile->name = (char*) malloc(strlen(filename) + 1);
			if(pfile->name == NULL)
			{
				free(pfile);
				ufs_error_code = UFS_ERR_NO_MEM;
				return -1;
			}
			strcpy(pfile->name, filename);

			pfile->block_list = NULL;
			pfile->last_block = NULL;
			pfile->refs = 0;
			pfile->next = NULL;
			pfile->prev = NULL;
			pfile->filesize = 0;
			pfile->is_ghost = false;

			if(file_list == NULL)
			{
				file_list = pfile;
			}
			else
			{
				struct file *last = file_list;
				while(last->next) last = last->next;
				last->next = pfile;
				pfile->prev = last;
			}
		}
		else
		{
			ufs_error_code = UFS_ERR_NO_FILE;
			return -1;
		}
	}

	struct filedesc *fdesc = (struct filedesc*) malloc(sizeof(struct filedesc));
	if(fdesc == NULL) { ufs_error_code = UFS_ERR_NO_MEM; return -1; }

	fdesc->file = pfile;
	fdesc->flags = flags;
	fdesc->offset = 0;

	int fd_index = get_fd_index();

	file_descriptors[fd_index] = fdesc;
	pfile->refs++;

	ufs_error_code = UFS_ERR_NO_ERR;

	return fd_index;
}

ssize_t
ufs_write(int fd, const char *buf, size_t size)
{
	if(fd < 0 || fd >= file_descriptor_count) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }
	if(file_descriptors[fd] == NULL) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }
	if(file_descriptors[fd]->file == NULL) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }

	if(file_descriptors[fd]->flags & UFS_READ_ONLY) { ufs_error_code = UFS_ERR_NO_PERMISSION; return -1; }

	struct filedesc *fdesc = file_descriptors[fd];
	struct file *file = fdesc->file;

	if(fdesc->offset + size > MAX_FILE_SIZE){
		ufs_error_code = UFS_ERR_NO_MEM;
		return -1;
	}

	if(file->block_list == NULL){
		file->block_list = (struct block*) malloc(sizeof(struct block));
		if(file->block_list == NULL) { ufs_error_code = UFS_ERR_NO_MEM; return -1; }
		file->block_list->memory = (char*) malloc(BLOCK_SIZE);
		if(file->block_list->memory == NULL) { free(file->block_list); ufs_error_code = UFS_ERR_NO_MEM;  return -1;  }
		file->block_list->next = NULL;
		file->block_list->prev = NULL;
		file->block_list->occupied = 0;
		file->last_block = file->block_list;
	}

	int block_num = fdesc->offset / BLOCK_SIZE;
	int byte_offset = fdesc->offset % BLOCK_SIZE;


	struct block *curr_block = file->block_list;
	while(block_num--){
		
		if(curr_block->next == NULL){
			curr_block->next = (struct block*) malloc(sizeof(struct block));
			if(curr_block->next == NULL) { ufs_error_code = UFS_ERR_NO_MEM; return -1; }
			curr_block->next->memory = (char*) malloc(BLOCK_SIZE);
			if(curr_block->next->memory == NULL) { free(file->block_list); ufs_error_code = UFS_ERR_NO_MEM;  return -1;  }
			curr_block->next->next = NULL;
			curr_block->next->prev = curr_block;
			curr_block->next->occupied = 0;
			file->last_block = curr_block->next;
		}	

		curr_block = curr_block->next;
	} 

	int writen = 0;
	size_t bytes_left = size;

	while(bytes_left > 0){
		int space_in_block = BLOCK_SIZE - byte_offset;

		int bytes_to_write = space_in_block;
		if(bytes_left < (size_t) space_in_block) bytes_to_write = bytes_left;

	
		memcpy(curr_block->memory + byte_offset, buf + writen, bytes_to_write);

		if(byte_offset + bytes_to_write > curr_block->occupied) curr_block->occupied = byte_offset + bytes_to_write;

		writen += bytes_to_write;
		bytes_left -= bytes_to_write;
		fdesc->offset += bytes_to_write;
		byte_offset = 0;

		if(fdesc->offset > file->filesize) file->filesize = fdesc->offset;
		
		if(bytes_left > 0){
			if(curr_block->next == NULL){
				struct block *new_block = (struct block*) malloc(sizeof(struct block));
				if(new_block == NULL) { ufs_error_code = UFS_ERR_NO_MEM; return writen; }

				new_block->memory = (char*) malloc(BLOCK_SIZE);
				if(new_block->memory == NULL)
				{
					free(new_block);
					ufs_error_code = UFS_ERR_NO_MEM;
					return writen;
				}

				new_block->next = NULL;
				new_block->prev = curr_block;
				new_block->occupied = 0;

				curr_block->next = new_block;
				file->last_block = new_block;
			}
			curr_block = curr_block->next;
		}
	}

	ufs_error_code = UFS_ERR_NO_ERR;
	return writen;
}

ssize_t
ufs_read(int fd, char *buf, size_t size)
{
	ufs_error_code = UFS_ERR_NO_ERR;

	// Проверка корректности дескриптора
	if(fd < 0 || fd >= file_descriptor_count) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }
	if(file_descriptors[fd] == NULL) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }
	if(file_descriptors[fd]->file == NULL) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }

	if(file_descriptors[fd]->flags & UFS_WRITE_ONLY) { ufs_error_code = UFS_ERR_NO_PERMISSION; return -1; }
	
	struct filedesc *fdesc = file_descriptors[fd];
	struct file *file = fdesc->file;
	
	// Проверка на пустой файл
	if(file->block_list == NULL || file->filesize == 0) return 0; // Конец файла, ничего не прочитано
	
	// Если offset за пределами файла, возвращаем 0
	if(fdesc->offset >= file->filesize) return 0;
	
	
	// Определяем, сколько байт реально можно прочитать
	size_t bytes_readable = size;
	if(fdesc->offset + (int)size > file->filesize)
	{
		bytes_readable = file->filesize - fdesc->offset;
	}

	// Находим блок, с которого начинаем чтение
	int block_num = fdesc->offset / BLOCK_SIZE;
	int byte_offset = fdesc->offset % BLOCK_SIZE;
	
	struct block *curr_block = file->block_list;
	
	// Добираемся до нужного блока
	for(int i = 0; i < block_num; i++)
	{
		if(curr_block == NULL)
		{
			ufs_error_code = UFS_ERR_NO_FILE;
			return -1;
		}
		curr_block = curr_block->next;
	}
	
	if(curr_block == NULL) return 0; // Странная ситуация, но лучше вернуть 0
	
	
	size_t readen = 0;
	size_t bytes_left = bytes_readable;
	
	// Читаем данные
	while(bytes_left > 0 && curr_block != NULL)
	{
		// Сколько байт доступно в текущем блоке начиная с byte_offset
		int available_in_block = curr_block->occupied - byte_offset;
		if(available_in_block <= 0)
		{
			// Если в текущем блоке нет данных, переходим к следующему
			curr_block = curr_block->next;
			byte_offset = 0;
			continue;
		}
		
		// Сколько байт можем прочитать из текущего блока
		int bytes_to_read = bytes_left;
		if(bytes_to_read > available_in_block)
		{
			bytes_to_read = available_in_block;
		}
		
		// Копируем данные
		memcpy(buf + readen, curr_block->memory + byte_offset, bytes_to_read);
		
		// Обновляем счетчики
		readen += bytes_to_read;
		bytes_left -= bytes_to_read;
		fdesc->offset += bytes_to_read;
		byte_offset += bytes_to_read;
		
		// Если дошли до конца блока, переходим к следующему
		if(byte_offset >= curr_block->occupied)
		{
			curr_block = curr_block->next;
			byte_offset = 0;
		}
	}
	
	ufs_error_code = UFS_ERR_NO_ERR;
	return readen;
}

int
ufs_close(int fd)
{
	if(fd < 0 || fd >= file_descriptor_count)
	{
		ufs_error_code = UFS_ERR_NO_FILE;
		return -1;
	}

	if(file_descriptors[fd] == NULL)
	{
		ufs_error_code = UFS_ERR_NO_FILE;
		return -1;
	}

	if(file_descriptors[fd]->file && file_descriptors[fd]->file->refs == 0) 
	{
		ufs_error_code = UFS_ERR_NO_FILE;
		return -1;
	}

	if(file_descriptors[fd]->file) file_descriptors[fd]->file->refs--;
	else return 0;

	

	if(file_descriptors[fd]->file->refs == 0)
	{
		

		free(file_descriptors[fd]);	
		file_descriptors[fd] = NULL;
	}

	return 0;
}

int
ufs_delete(const char *filename)
{
	struct file **p = &file_list;
	ufs_error_code = UFS_ERR_NO_ERR;

	while(*p)
	{
		if(strcmp((*p)->name, filename) == 0) break;
		(*p) = (*p)->next;
	}
	if((*p) == NULL) return 0;
	if((*p)->is_ghost) return 0;

	if((*p)->refs == 0)
	{
		if((*p)->prev) (*p)->prev->next = (*p)->next;
		if((*p)->next) (*p)->next->prev = (*p)->prev;

		struct block *pb = (*p)->block_list;
		while(pb != NULL){
			struct block *temp = pb->next;
			free(pb->memory);
			pb->memory = NULL;
			free(pb);
			pb = temp;
		}

		free((*p)->name);
		free((*p));
		*p = NULL;
		return 0;
	}

	(*p)->is_ghost = true;

	return 0;
}

#if NEED_RESIZE

int
ufs_resize(int fd, size_t new_size)
{
	ufs_error_code = UFS_ERR_NO_ERR;

	if(fd < 0 || fd >= file_descriptor_count) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }
	if(file_descriptors[fd] == NULL) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }
	if(file_descriptors[fd]->file == NULL) { ufs_error_code = UFS_ERR_NO_FILE; return -1; }

	if(file_descriptors[fd]->flags & UFS_READ_ONLY) { ufs_error_code = UFS_ERR_NO_PERMISSION; return -1; }
	
	struct filedesc *fdesc = file_descriptors[fd];
	struct file *file = fdesc->file;
	
	if(file->filesize == new_size) return 0;

	if(file->filesize > new_size)
	{

		int block_num = new_size / BLOCK_SIZE;
		int byte_offset = new_size % BLOCK_SIZE;

		struct block *curr_block = file->block_list;

		for(int i = 0; i < block_num; i++) curr_block = curr_block->next;
		file->last_block = curr_block;

		curr_block->occupied = byte_offset;

		struct block *p = curr_block->next;
		curr_block->next = NULL;

		

		while(p != NULL)
		{
			struct block *ptemp = p->next;
			free(p->memory); p->memory = NULL;
			free(p);
			p = ptemp;
		}

		return 0;
	}

	int block_num = new_size / BLOCK_SIZE;
	int byte_offset = new_size % BLOCK_SIZE;

	struct block *curr_block = file->block_list;
	while(block_num--){
		
		if(curr_block->next == NULL){
			curr_block->next = (struct block*) malloc(sizeof(struct block));
			curr_block->next->memory = (char*) malloc(BLOCK_SIZE);
			curr_block->next->next = NULL;
			curr_block->next->prev = curr_block;
			curr_block->next->occupied = 0;
			file->last_block = curr_block->next;
		}	

		curr_block = curr_block->next;
	} 

	curr_block->occupied = byte_offset;
	file->last_block = curr_block;
	file->filesize = new_size;

	return 0;
}

#endif

void
ufs_destroy(void)
{
}
