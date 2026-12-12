CC ?= $(CROSS_COMPILE)gcc

CFLAGS ?= -Wall -Werror
LDFLAGS ?= -pthread
EXTRA_CFLAGS ?=

TARGET = aesdsocket 
SRC = aesdsocket.c

all default: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(SRC) $(LDFLAGS) -o $(TARGET)

clean:
	rm -f $(TARGET) *.o 
