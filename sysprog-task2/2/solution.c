#include "parser.h"

#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>


#if 0
#define DEBUG_PRINT(...) printf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...)
#endif


static bool 
execute_builtin_cmds(const struct expr *e)
{
	if(e->type != EXPR_TYPE_COMMAND)
		return false;

	if(!strncmp(e->cmd.exe, "cd", strlen("cd")))
	{
		char *path = e->cmd.arg_count ? e->cmd.args[0] : getenv("HOME");

		if(chdir(path) == -1)
		{
			perror(path);
			exit(EXIT_FAILURE);
		}

		return true;
	}

	return false;
}

/*
void sigchld_handler(int){
    while (waitpid(-1, NULL, WNOHANG) > 0);
}
*/

static int
execute_command_line(const struct command_line *line)
{
	assert(line != NULL);

	int last_cmd_exitcode = 0;
	int exitcode = 0;
	
	const struct expr *e = line->head;

	int num_cmds = 0;
	while (e != NULL){
		if(e->type == EXPR_TYPE_COMMAND) num_cmds++;
		e = e->next;
	}

	e = line->head;


	pid_t pids[num_cmds];
	int pid_cnt = 0;

	int pipe_prev[2] = {-1, -1};

	bool skipped = false;

	bool last_builtin = false;
	
	while (e != NULL)
	{
		if (e->type == EXPR_TYPE_COMMAND)
		{
			if(skipped)
			{
				if(pipe_prev[0] != -1) {
					close(pipe_prev[0]);
					close(pipe_prev[1]);
					pipe_prev[0] = pipe_prev[1] = -1;
				}
				
				skipped = false;
				e = e->next;
				continue;
			}

			

			if(execute_builtin_cmds(e))
			{ 
				last_builtin = true;
				e = e->next; continue; 
			}

			if(!strncmp(e->cmd.exe, "exit", strlen("exit")))
			{
				last_builtin = true;

				last_cmd_exitcode = e->cmd.arg_count ? strtol(e->cmd.args[0], NULL, 10) : 0;
				exitcode = last_cmd_exitcode;

				DEBUG_PRINT(">>>>> %s    %d   %d\n", e->cmd.exe, exitcode, skipped);

				if(pid_cnt == 0 && e->next == NULL) // begin
				{
					exitcode |= 0x80000000;
					return exitcode;
				}

				for(int i = 0; i < num_cmds; i++) {
					waitpid(pids[i], NULL, 0);
				}		

				close(pipe_prev[0]);
				close(pipe_prev[1]);

				pipe_prev[0] = -1;
				pipe_prev[1] = -1;

				pid_cnt = 0;

				e = e->next;
				continue;
			}

			int pipe_next[2] = {-1,-1};
			if(e->next != NULL && (e->next->type == EXPR_TYPE_COMMAND || e->next->type == EXPR_TYPE_PIPE))
			{
    			if(pipe(pipe_next) == -1) { perror("pipe"); exit(EXIT_FAILURE); }
			}

			pid_t pid = fork();
			if(pid == -1) { perror("fork"); exit(EXIT_FAILURE); }

			last_builtin = false;

			//============================================
			//============= THIS IS CHILD ================
			//============================================
			if(pid == 0)
			{
				if(pipe_prev[0] != -1){
					dup2(pipe_prev[0], STDIN_FILENO);
					close(pipe_prev[0]);
					close(pipe_prev[1]);
				}

				if(pipe_next[1] != -1){
					dup2(pipe_next[1], STDOUT_FILENO);
					close(pipe_next[0]);
					close(pipe_next[1]);
				}

				if(
					e->next == NULL &&
					(line->out_type == OUTPUT_TYPE_FILE_NEW ||
					line->out_type == OUTPUT_TYPE_FILE_APPEND)
				){
					int flags = O_WRONLY;

					if(line->out_type == OUTPUT_TYPE_FILE_APPEND)
						flags |= O_APPEND;

					if(line->out_type == OUTPUT_TYPE_FILE_NEW)
						flags |= O_CREAT | O_TRUNC;

					int fid = open(line->out_file, flags, 0644);

					dup2(fid, STDOUT_FILENO);
					close(fid);
				}

				if(pipe_prev[0] != -1) { close(pipe_prev[0]); close(pipe_prev[1]); }
				if(pipe_next[0] != -1) { close(pipe_next[0]); close(pipe_next[1]); }

				char *args[e->cmd.arg_count + 2];
				args[0] = e->cmd.exe;

				for(uint32_t i = 0; i < e->cmd.arg_count; i++)
					args[i + 1] = e->cmd.args[i];

				args[e->cmd.arg_count + 1] = NULL;

				
				int ret = execvp(e->cmd.exe, args);
				if (ret == -1)
				{
					perror(e->cmd.exe);
					exit(EXIT_FAILURE);
				}

				exit(errno);
			} 

			//============================================
			//============= THIS IS PARENT ===============
			//============================================

			pids[pid_cnt++] = pid;


			if(pipe_prev[0] != -1){
				close(pipe_prev[0]);
				close(pipe_prev[1]);
			}

			pipe_prev[0] = pipe_next[0];
			pipe_prev[1] = pipe_next[1];
	
		} 
		else if (e->type == EXPR_TYPE_PIPE) 
		{
			
		} 
		else if (e->type == EXPR_TYPE_AND) 
		{
			
			if(last_builtin && last_cmd_exitcode != EXIT_SUCCESS)
			{
				skipped = true;
			} 
			else 
			{
				waitpid(pids[pid_cnt-1], &exitcode, 0);
				exitcode = WEXITSTATUS(exitcode);
				if(exitcode == EXIT_FAILURE)
					skipped = true;
			}
			
		} 
		else if (e->type == EXPR_TYPE_OR) 
		{
			
			waitpid(pids[pid_cnt-1], &exitcode, 0);
			exitcode = WEXITSTATUS(exitcode);
			if(exitcode == EXIT_SUCCESS)
				skipped = true;
			
		} 
		else 
		{
			assert(false);
		}

		e = e->next;
	}
/*
	if(line->is_background) 
	{
		struct sigaction sa;
		sa.sa_handler = sigchld_handler;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART;
		
		if (sigaction(SIGCHLD, &sa, NULL) == -1) {
			perror("sigaction");
			exit(1);
		}

		return 0;
	}
*/	
	fflush(stdout);
	fflush(stderr);

	for(int i = 0; i < pid_cnt; i++) {
		int status;
		waitpid(pids[i], &status, 0);
		last_cmd_exitcode = WEXITSTATUS(status);
	}
	exitcode = last_cmd_exitcode;

	return exitcode;
}







int main(void)
{
	const size_t buf_size = 1024;
	char buf[buf_size];
	int rc;
	struct parser *p = parser_new();

	int exitcode = 0;

	while ((rc = read(STDIN_FILENO, buf, buf_size)) > 0) 
	{
		parser_feed(p, buf, rc);
		struct command_line *line = NULL;

		while (true) 
		{
			enum parser_error err = parser_pop_next(p, &line);

			if (err == PARSER_ERR_NONE && line == NULL) break;
			
			if (err != PARSER_ERR_NONE) 
			{
				printf("Error: %d\n", (int)err);
				continue;
			}

			exitcode = execute_command_line(line);

			bool finish = ((uint32_t)exitcode & 0x80000000) == 0x80000000;
			

			command_line_delete(line);

			

			if(finish == 1) 
			{
				parser_delete(p);
				exit(exitcode);
			} 

		}
	}
	
	parser_delete(p);

	fflush(stdout);
	fflush(stderr);

	return exitcode;
}
