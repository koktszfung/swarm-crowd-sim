CC      ?= gcc
STD     ?= -std=c17
WARN    ?= -Wall -Wextra -Werror
OPT     ?= -O3
OMP     ?= -fopenmp
CFLAGS  := $(OPT) $(OMP) $(WARN) $(STD)
LDFLAGS := -lSDL2 -lSDL2_ttf -lm

SRCS := main.c swarm.c mob.c walls.c scenario.c scene_draw.c portrait_draw.c frames.c render.c vfx.c ai_general.c
HDRS := common.h swarm.h walls.h mob.h scenario.h scene_draw.h portrait_draw.h render.h vfx.h ai_general.h
TARGET := main

.PHONY: all release debug asan test bench train clean

all: release

release: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

debug:
	$(CC) -O0 -g $(OMP) $(WARN) $(STD) $(SRCS) -o $(TARGET) $(LDFLAGS)

asan:
	$(CC) -O1 -g -fsanitize=address,undefined $(OMP) $(WARN) $(STD) $(SRCS) -o $(TARGET) $(LDFLAGS)

bench_balance: tools/bench_balance.c swarm.c mob.c walls.c ai_general.c $(HDRS)
	$(CC) $(CFLAGS) -I. tools/bench_balance.c swarm.c mob.c walls.c ai_general.c -o bench_balance -lm

bench: bench_balance
	./bench_balance --seeds 10

train_general: tools/train_general.c swarm.c mob.c walls.c scenario.c ai_general.c $(HDRS)
	$(CC) $(CFLAGS) -I. tools/train_general.c swarm.c mob.c walls.c scenario.c ai_general.c -o train_general -lm

train: train_general
	./train_general --pop 24 --gens 12 --seeds 1

test: $(TARGET)
	$(CC) $(CFLAGS) -I. tools/test_formations.c swarm.c mob.c walls.c ai_general.c -o /tmp/test_formations -lm
	/tmp/test_formations
	rm -f /tmp/test_formations
	bash tools/test_regression.sh

clean:
	rm -f $(TARGET) bench_balance train_general
