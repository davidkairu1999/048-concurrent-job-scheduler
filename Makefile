CC = clang
PYTHON ?= python3
BUILD ?= build
CFLAGS ?= -std=c17 -O2 -g -Wall -Wextra -Wpedantic -Werror
CPPFLAGS = -Iinclude
LDFLAGS ?=

.PHONY: all debug test asan ubsan tsan coverage demo clean
all: $(BUILD)/job-scheduler

$(BUILD):
	mkdir -p $@

$(BUILD)/job-scheduler: src/main.c src/scheduler.c src/job_ops.c include/jobs.h include/job_ops.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread src/main.c src/scheduler.c src/job_ops.c $(LDFLAGS) -o $@

$(BUILD)/scheduler_faults.o: src/scheduler.c include/jobs.h include/job_ops.h tests/faults.h tests/gate.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -DP100_FAULT_WRAP -include tests/faults.h -include tests/gate.h -Djob_execute=test_job_execute -c src/scheduler.c -o $@

$(BUILD)/test_jobs: tests/test_jobs.c tests/faults.c tests/gate.c tests/faults.h tests/gate.h src/job_ops.c include/job_ops.h $(BUILD)/scheduler_faults.o
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread tests/test_jobs.c tests/faults.c tests/gate.c src/job_ops.c $(BUILD)/scheduler_faults.o $(LDFLAGS) -o $@

debug:
	$(MAKE) BUILD=build/debug CFLAGS='-std=c17 -O0 -g3 -Wall -Wextra -Wpedantic -Werror' all

test: $(BUILD)/job-scheduler $(BUILD)/test_jobs
	$(PYTHON) -c 'import subprocess; subprocess.run(["$(BUILD)/test_jobs"], check=True, timeout=30)'
	JOBS_BIN=$(abspath $(BUILD)/job-scheduler) $(PYTHON) -m unittest discover -s tests -p 'test_integration.py' -v

asan:
	$(MAKE) BUILD=build/asan CFLAGS='-std=c17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -fsanitize=address' LDFLAGS=-fsanitize=address test

ubsan:
	$(MAKE) BUILD=build/ubsan CFLAGS='-std=c17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -fsanitize=undefined -fno-sanitize-recover=all' LDFLAGS=-fsanitize=undefined test

tsan:
	$(PYTHON) scripts/tsan.py

coverage:
	$(PYTHON) scripts/coverage.py

demo: all
	$(BUILD)/job-scheduler --demo

clean:
	rm -rf build
