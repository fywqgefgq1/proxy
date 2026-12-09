GCC = gcc
LDFLAGS = -lrt -pthread
SANITIZE_FLAGS = -fsanitize=address,undefined -fno-omit-frame-pointer -g
TARGET = proxy
SRCS = proxy.c \
       parser.c \
       cache.c

OBJS = $(SRCS:.c=.o)
SAN_OBJS = $(SRCS:.c=.san.o)

PORT ?= 80
PROXY_ARGS = --port $(PORT)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(GCC) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(GCC) -c $< -o $@

%.san.o: %.c
	$(GCC) $(SANITIZE_FLAGS) -c $< -o $@

$(TARGET)_san: $(SAN_OBJS)
	$(GCC) $(SANITIZE_FLAGS) -o $@ $^ $(LDFLAGS)

run: $(TARGET)
	sudo ./$(TARGET) $(PROXY_ARGS)

run-san: $(TARGET)_san
	sudo ./$(TARGET)_san $(PROXY_ARGS)

clean:
	rm -f $(OBJS) $(SAN_OBJS) $(TARGET) $(TARGET)_san

.PHONY: all clean run run-san