CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -D_GNU_SOURCE

TARGET = loglist
LIB = libloglist.a
LIBOBJS = loglistfunc.o
TEST = test_loglist

.PHONY: all clean test

all: $(TARGET)

$(LIB): $(LIBOBJS)
	ar rcs $@ $(LIBOBJS)

$(TARGET): loglist.o $(LIB)
	$(CC) $(CFLAGS) -o $@ loglist.o $(LIB)

$(TEST): test_loglist.o $(LIB)
	$(CC) $(CFLAGS) -o $@ test_loglist.o $(LIB)

test: $(TEST)
	./$(TEST)

%.o: %.c loglist.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f loglist.o test_loglist.o $(LIBOBJS) $(LIB) $(TARGET) $(TEST)
