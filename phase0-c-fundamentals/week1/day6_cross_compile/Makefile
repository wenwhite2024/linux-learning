CROSS_COMPILE ?= 
CC = $(CROSS_COMPILE)gcc

TARGET = hello
SRCS = hello_world.c
OBJS = $(SRCS:.c=.o)

.PHONY: all clean install

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) -o $@ $^

%.o: %.c
	$(CC) -c $< -o $@

install: $(TARGET)
	@echo "正在将 $(TARGET) 部署到开发板目录..."
	mkdir -p deploy
	cp $(TARGET) deploy/

clean:
	rm -f $(OBJS) $(TARGET)
	rm -rf deploy
