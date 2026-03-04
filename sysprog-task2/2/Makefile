GCC_FLAGS = -Wextra -Werror -Wall -g -Wno-gnu-folding-constant

all:
	gcc $(GCC_FLAGS) solution.c parser.c  -o mybash
#	gcc $(GCC_FLAGS) solution.c parser.c ../utils/heap_help/heap_help.c -o mybash

# For automatic testing systems to be able to just build whatever was submitted
# by a student.
test_glob:
	gcc $(GCC_FLAGS) *.c -o mybash
