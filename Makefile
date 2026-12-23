CC          := gcc
BASE_CFLAGS := -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -Werror
REL_CFLAGS  := $(BASE_CFLAGS) -O2 -g
ASAN_CFLAGS := $(BASE_CFLAGS) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
TSAN_CFLAGS := $(BASE_CFLAGS) -O1 -g -fsanitize=thread -fno-omit-frame-pointer

INC_CORE := -Icommon -Iworkgen -Iproc -Isched -Imetrics -Icharts
LD_CORE  := -lm -pthread
GUI_CFLAGS := $(shell pkg-config --cflags gtk4 libadwaita-1 json-glib-1.0 cairo)
GUI_LIBS   := $(shell pkg-config --libs gtk4 libadwaita-1 json-glib-1.0 cairo)
CHART_CFLAGS := $(shell pkg-config --cflags cairo)
CHART_LIBS   := $(shell pkg-config --libs cairo)
FONTCONFIG_CFLAGS := $(shell pkg-config --cflags fontconfig)
FONTCONFIG_LIBS   := $(shell pkg-config --libs fontconfig)

COMMON_SRC    := common/common.c workgen/workload_io.c
PROC_SRC      := proc/ipc.c proc/launcher.c
SCHED_SRC     := sched/ready_queue.c sched/engine.c \
                 sched/fcfs.c sched/sjf.c sched/srtf.c \
                 sched/prio.c sched/rr.c sched/mlfq.c \
                 sched/runner.c
EXPORT_SRC    := metrics/export_json.c metrics/export_csv.c
GUI_SRC       := common/common.c workgen/workload_io.c metrics/export_csv.c \
                 charts/chart.c gui/main.c
REPORT_SRC    := $(COMMON_SRC) $(PROC_SRC) $(SCHED_SRC) $(EXPORT_SRC) \
                 charts/chart.c reports/reportgen.c

WORKGEN_SRC   := $(COMMON_SRC) workgen/workgen.c
WORKER_SRC    := $(COMMON_SRC) proc/ipc.c proc/worker.c
SCHEDSIM_SRC  := $(COMMON_SRC) $(PROC_SRC) $(SCHED_SRC) $(EXPORT_SRC) cli/main.c

TEST_WL_SRC   := $(COMMON_SRC) tests/test_workload.c
TEST_IPC_SRC  := $(COMMON_SRC) $(PROC_SRC) tests/test_ipc.c
TEST_ENG_SRC  := $(COMMON_SRC) $(SCHED_SRC) tests/test_engine.c
TEST_HC_SRC   := $(COMMON_SRC) $(SCHED_SRC) tests/test_hand_calc.c
TEST_INV_SRC  := $(COMMON_SRC) $(SCHED_SRC) tests/test_invariants.c
TEST_CHART_SRC := common/common.c charts/chart.c tests/test_chart.c

WORKGEN_BIN  := build/workgen/workgen
WORKER_BIN   := build/worker
SCHEDSIM_BIN := build/schedsim
SCHEDGUI_BIN := build/schedsim-gui
REPORT_BIN   := build/reportgen
BASELINE_NAMES := cpu_bound io_bound mixed
BUILD_REL    := build/rel
BUILD_ASAN   := build/asan
BUILD_TSAN   := build/tsan

.PHONY: all compat compat-workgen compat-worker compat-schedsim compat-schedgui compat-reportgen compat-assets
.PHONY: asan tsan test test-workload test-ipc test-engine test-hand test-inv test-chart test-report test-baselines workloads report clean

all: $(WORKGEN_BIN) $(WORKER_BIN) $(SCHEDSIM_BIN) $(SCHEDGUI_BIN) $(REPORT_BIN) compat

$(BUILD_REL):
	mkdir -p $(BUILD_REL)

$(BUILD_ASAN):
	mkdir -p $(BUILD_ASAN)

$(BUILD_TSAN):
	mkdir -p $(BUILD_TSAN)

$(WORKGEN_BIN): $(WORKGEN_SRC)
	mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(WORKGEN_SRC) $(LD_CORE)

$(WORKER_BIN): $(WORKER_SRC)
	mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(WORKER_SRC) $(LD_CORE)

$(SCHEDSIM_BIN): $(SCHEDSIM_SRC)
	mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(SCHEDSIM_SRC) $(LD_CORE)

$(SCHEDGUI_BIN): $(GUI_SRC) $(SCHEDSIM_BIN) $(WORKER_BIN)
	mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) $(INC_CORE) $(GUI_CFLAGS) -o $@ $(GUI_SRC) $(LD_CORE) $(GUI_LIBS)

$(REPORT_BIN): $(REPORT_SRC)
	mkdir -p $(dir $@)
	$(CC) $(REL_CFLAGS) $(INC_CORE) $(CHART_CFLAGS) $(FONTCONFIG_CFLAGS) -o $@ $(REPORT_SRC) $(LD_CORE) $(CHART_LIBS) $(FONTCONFIG_LIBS)

compat: compat-workgen compat-worker compat-schedsim compat-schedgui compat-reportgen compat-assets

compat-workgen: $(WORKGEN_BIN)
	ln -sfn ../build/workgen/workgen workgen/workgen

compat-worker: $(WORKER_BIN)
	ln -sfn build/worker worker

compat-schedsim: $(SCHEDSIM_BIN)
	ln -sfn build/schedsim schedsim

compat-schedgui: $(SCHEDGUI_BIN)
	ln -sfn build/schedsim-gui schedsim-gui

compat-reportgen: $(REPORT_BIN)
	ln -sfn build/reportgen reportgen

compat-assets:
	mkdir -p build
	if [ ! -e build/workloads ] && [ ! -L build/workloads ]; then ln -s ../workloads build/workloads; fi
	if [ ! -e build/reports ] && [ ! -L build/reports ]; then ln -s ../reports build/reports; fi

report: $(REPORT_BIN) compat-worker
	./$(REPORT_BIN) --out-dir reports

workloads: $(WORKGEN_BIN)
	bash workgen/gen_workloads.sh $(WORKGEN_BIN)

$(BUILD_REL)/test_workload: $(TEST_WL_SRC) | $(BUILD_REL)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(TEST_WL_SRC) $(LD_CORE)

$(BUILD_REL)/test_ipc: $(TEST_IPC_SRC) $(WORKER_BIN) | $(BUILD_REL)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(TEST_IPC_SRC) $(LD_CORE)

$(BUILD_REL)/test_engine: $(TEST_ENG_SRC) | $(BUILD_REL)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(TEST_ENG_SRC) $(LD_CORE)

$(BUILD_REL)/test_hand_calc: $(TEST_HC_SRC) | $(BUILD_REL)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(TEST_HC_SRC) $(LD_CORE)

$(BUILD_REL)/test_invariants: $(TEST_INV_SRC) | $(BUILD_REL)
	$(CC) $(REL_CFLAGS) $(INC_CORE) -o $@ $(TEST_INV_SRC) $(LD_CORE)

$(BUILD_REL)/test_chart: $(TEST_CHART_SRC) | $(BUILD_REL)
	$(CC) $(REL_CFLAGS) $(INC_CORE) $(CHART_CFLAGS) $(FONTCONFIG_CFLAGS) -o $@ $(TEST_CHART_SRC) $(LD_CORE) $(CHART_LIBS) $(FONTCONFIG_LIBS)

test-workload: $(BUILD_REL)/test_workload $(WORKGEN_BIN)
	./$(BUILD_REL)/test_workload
	bash -c 'set -euo pipefail; \
	  t1=$$(mktemp); t2=$$(mktemp); trap "rm -f $$t1 $$t2" EXIT; \
	  ./$(WORKGEN_BIN) --type mixed --seed 3003 --count 12 -o "$$t1"; \
	  ./$(WORKGEN_BIN) --type mixed --seed 3003 --count 12 -o "$$t2"; \
	  cmp -s "$$t1" "$$t2"; \
	  echo "[PASS] workgen determinism (same seed -> identical bytes)"'

test-ipc: $(BUILD_REL)/test_ipc compat-worker
	./$(BUILD_REL)/test_ipc

test-engine: $(BUILD_REL)/test_engine
	./$(BUILD_REL)/test_engine

test-hand: $(BUILD_REL)/test_hand_calc
	./$(BUILD_REL)/test_hand_calc

test-inv: $(BUILD_REL)/test_invariants
	./$(BUILD_REL)/test_invariants

test-chart: $(BUILD_REL)/test_chart
	./$(BUILD_REL)/test_chart

test-report: $(REPORT_BIN) compat-worker
	bash tests/test_report.sh ./$(REPORT_BIN)

test-baselines: $(SCHEDSIM_BIN) $(WORKER_BIN)
	@set -eu; \
	for name in $(BASELINE_NAMES); do \
	  ./$(SCHEDSIM_BIN) --file "workloads/$$name.txt" --format csv > "build/$$name.csv"; \
	  if ! cmp -s "tests/baselines/$$name.csv" "build/$$name.csv"; then \
	    diff -u "tests/baselines/$$name.csv" "build/$$name.csv" || true; exit 1; \
	  fi; \
	  ./$(SCHEDSIM_BIN) --file "workloads/$$name.txt" --format csv-procs > "build/$$name-processes.raw.csv"; \
	  cut -d, -f1-2,4- "build/$$name-processes.raw.csv" > "build/$$name-processes.csv"; \
	  if ! cmp -s "tests/baselines/$$name-processes.csv" "build/$$name-processes.csv"; then \
	    diff -u "tests/baselines/$$name-processes.csv" "build/$$name-processes.csv" || true; exit 1; \
	  fi; \
	  printf '[PASS] baseline summaries and per-process metrics: %s\n' "$$name"; \
	done; \
	rm -f build/*-processes.raw.csv

test: test-workload test-ipc test-engine test-hand test-inv test-chart test-report test-baselines

asan: $(BUILD_ASAN)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/workgen $(WORKGEN_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/worker $(WORKER_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/schedsim $(SCHEDSIM_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/test_workload $(TEST_WL_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/test_ipc $(TEST_IPC_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/test_engine $(TEST_ENG_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/test_hand_calc $(TEST_HC_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) -o $(BUILD_ASAN)/test_invariants $(TEST_INV_SRC) $(LD_CORE)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) $(CHART_CFLAGS) $(FONTCONFIG_CFLAGS) -o $(BUILD_ASAN)/test_chart $(TEST_CHART_SRC) $(LD_CORE) $(CHART_LIBS) $(FONTCONFIG_LIBS)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) $(GUI_CFLAGS) -o $(BUILD_ASAN)/schedsim-gui $(GUI_SRC) $(LD_CORE) $(GUI_LIBS)
	$(CC) $(ASAN_CFLAGS) $(INC_CORE) $(CHART_CFLAGS) $(FONTCONFIG_CFLAGS) -o $(BUILD_ASAN)/reportgen $(REPORT_SRC) $(LD_CORE) $(CHART_LIBS) $(FONTCONFIG_LIBS)

tsan: $(BUILD_TSAN)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/workgen $(WORKGEN_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/worker $(WORKER_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/schedsim $(SCHEDSIM_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/test_workload $(TEST_WL_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/test_ipc $(TEST_IPC_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/test_engine $(TEST_ENG_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/test_hand_calc $(TEST_HC_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) -o $(BUILD_TSAN)/test_invariants $(TEST_INV_SRC) $(LD_CORE)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) $(CHART_CFLAGS) $(FONTCONFIG_CFLAGS) -o $(BUILD_TSAN)/test_chart $(TEST_CHART_SRC) $(LD_CORE) $(CHART_LIBS) $(FONTCONFIG_LIBS)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) $(GUI_CFLAGS) -o $(BUILD_TSAN)/schedsim-gui $(GUI_SRC) $(LD_CORE) $(GUI_LIBS)
	$(CC) $(TSAN_CFLAGS) $(INC_CORE) $(CHART_CFLAGS) $(FONTCONFIG_CFLAGS) -o $(BUILD_TSAN)/reportgen $(REPORT_SRC) $(LD_CORE) $(CHART_LIBS) $(FONTCONFIG_LIBS)

clean:
	rm -rf build
	rm -f workgen/workgen schedsim worker schedsim-gui reportgen
