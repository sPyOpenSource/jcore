CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -O2
LDLIBS = -lm

SRCS = json.c tensor.c model.c main.c
OBJS = $(SRCS:.c=.o)
TARGET = run_model

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDLIBS)

%.o: %.c json.h tensor.h model.h
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET) /Users/xuyi/Source/OS/UEFI/models

clean:
	rm -f $(OBJS) $(TARGET)
