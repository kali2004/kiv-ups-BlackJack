CC = gcc

CFLAGS = -Wall -Wextra -g -std=c11 -fsanitize=address

TARGET = server

SRCS = main.c game.c state.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)