#include "chart.h"
#include "common.h"
#include "export.h"
#include "workload_io.h"

#include <adwaita.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if GLIB_CHECK_VERSION(2, 74, 0)
#define SCHEDSIM_APPLICATION_FLAGS G_APPLICATION_DEFAULT_FLAGS
#else
#define SCHEDSIM_APPLICATION_FLAGS G_APPLICATION_FLAGS_NONE
#endif

typedef struct {
    gchar *pid;
    gchar *arrival;
    gchar *priority;
    gchar *bursts;
    GtkWidget *error_label;
} WorkloadRow;

typedef struct {
    GtkApplication *application;
    GtkWidget *window;
    GtkWidget *stack;
    GtkWidget *status;
    GtkWidget *workload_grid;
    GtkWidget *generator_type;
    GtkWidget *generator_seed;
    GtkWidget *generator_count;
    GPtrArray *workload_rows;
    GtkTextView *process_view;
    GtkWidget *process_area;
    GtkWidget *timeline_area;
    GtkWidget *timeline_algorithm;
    GtkWidget *comparison_area;
    GtkWidget *timeline_state;
    GtkWidget *timeline_scale;
    GtkWidget *timeline_speed;
    GtkWidget *run_button;
    GtkWidget *global_run_button;
    GtkWidget *tuning_button;
    GtkWidget *tuning_status;
    GtkWidget *tuning_empty_state;
    GtkWidget *tuning_picture;
    GtkWidget *tuning_mlfq_picture;
    GtkWidget *compare_grid;
    GtkWidget *algorithm_checks[ALG_COUNT];
    GtkWidget *cs_spin;
    GtkWidget *alpha_spin;
    GtkWidget *tau0_spin;
    GtkWidget *aging_spin;
    GtkWidget *quantum_spin;
    GtkWidget *mlfq_quanta_entry;
    GtkWidget *mlfq_boost_spin;
    GtkWidget *sort_column;
    gchar *app_dir;
    gchar *workload_path;
    gchar *raw_json;
    gchar *temporary_workload;
    gchar *generator_temp;
    gchar *generator_snapshot;
    Workload workload;
    SimBatch batch;
    int32_t cursor_time;
    guint timer_id;
    int sort_by;
    bool sort_descending;
    bool running;
    bool generating;
    bool smoke_test;
    bool smoke_failed;
} AppState;

typedef enum {
    FILE_OPEN_WORKLOAD,
    FILE_SAVE_WORKLOAD,
    FILE_EXPORT_JSON,
    FILE_EXPORT_SUMMARY,
    FILE_EXPORT_PROCESSES,
    FILE_EXPORT_GANTT,
    FILE_EXPORT_COMPARE
} FileAction;

typedef struct {
    AppState *app;
    FileAction action;
} FileActionContext;

static void set_status(AppState *app, const char *message, bool is_error);
static void update_timeline(AppState *app);
static void rebuild_compare_table(AppState *app);
static gboolean smoke_run_simulation(gpointer user_data);
static void workload_duplicate_row(GtkButton *button, gpointer user_data);
static void workload_delete_row(GtkButton *button, gpointer user_data);
static void generate_workload_clicked(GtkButton *button, gpointer user_data);
static void fit_timeline_clicked(GtkButton *button, gpointer user_data);
static int parse_document(const char *json, Workload *workload, SimBatch *batch,
                          char **error_message);

static void free_gui_batch(SimBatch *batch) {
    for (size_t i = 0; i < batch->count; i++) {
        g_free(batch->results[i].proc_metrics);
        g_free(batch->results[i].segments);
        g_free(batch->results[i].transitions);
        g_free(batch->results[i].preds);
    }
    g_free(batch->results);
    memset(batch, 0, sizeof(*batch));
}

static void set_status(AppState *app, const char *message, bool is_error) {
    gtk_label_set_text(GTK_LABEL(app->status), message ? message : "");
    if (is_error) {
        gtk_widget_add_css_class(app->status, "error");
    } else {
        gtk_widget_remove_css_class(app->status, "error");
    }
}

static void set_run_buttons_sensitive(AppState *app, gboolean sensitive) {
    if (app->run_button) gtk_widget_set_sensitive(app->run_button, sensitive);
    if (app->global_run_button) gtk_widget_set_sensitive(app->global_run_button, sensitive);
}

static void set_tuning_status(AppState *app, const char *message, bool is_error) {
    gtk_label_set_text(GTK_LABEL(app->tuning_status), message ? message : "");
    if (is_error) {
        gtk_widget_add_css_class(app->tuning_status, "error");
    } else {
        gtk_widget_remove_css_class(app->tuning_status, "error");
    }
}

static void set_tuning_empty_state(AppState *app, const char *message) {
    gtk_label_set_text(GTK_LABEL(app->tuning_empty_state), message);
    gtk_widget_set_visible(app->tuning_empty_state, TRUE);
    gtk_widget_set_visible(app->tuning_picture, FALSE);
    gtk_widget_set_visible(app->tuning_mlfq_picture, FALSE);
}

static void install_app_styles(void) {
    static const char *css =
        ".navigation-sidebar {"
        "  background-color: @sidebar_bg_color;"
        "  padding: 10px 6px;"
        "}"
        ".navigation-sidebar row {"
        "  border-radius: 8px;"
        "  margin: 2px 4px;"
        "}"
        ".page-heading {"
        "  padding: 18px 20px;"
        "  background-color: @card_bg_color;"
        "  border: 1px solid @borders;"
        "  border-radius: 14px;"
        "}"
        ".page-heading .title-2 {"
        "  font-weight: 700;"
        "}"
        ".surface-card {"
        "  padding: 14px;"
        "  background-color: @card_bg_color;"
        "  border: 1px solid @borders;"
        "  border-radius: 12px;"
        "}"
        ".status-strip {"
        "  padding: 8px 12px;"
        "  border-radius: 10px;"
        "  background-color: @card_bg_color;"
        "}"
        ".status-strip.error {"
        "  background-color: @error_bg_color;"
        "}";
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, css, -1);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

static void add_surface_style(GtkWidget *widget) {
    gtk_widget_add_css_class(widget, "surface-card");
}

static WorkloadRow *workload_row_new(const char *pid, const char *arrival,
                                     const char *priority, const char *bursts) {
    WorkloadRow *row = g_new0(WorkloadRow, 1);
    row->pid = g_strdup(pid ? pid : "");
    row->arrival = g_strdup(arrival ? arrival : "");
    row->priority = g_strdup(priority ? priority : "");
    row->bursts = g_strdup(bursts ? bursts : "");
    return row;
}

static void workload_row_free(gpointer data) {
    WorkloadRow *row = data;
    if (!row) return;
    g_free(row->pid);
    g_free(row->arrival);
    g_free(row->priority);
    g_free(row->bursts);
    g_free(row);
}

static gchar *workload_rows_to_text(AppState *app) {
    GString *text = g_string_new(NULL);
    for (guint i = 0; i < app->workload_rows->len; i++) {
        const WorkloadRow *row = g_ptr_array_index(app->workload_rows, i);
        g_string_append_printf(text, "%s %s %s %s\n", row->pid, row->arrival,
                               row->priority, row->bursts);
    }
    return g_string_free(text, FALSE);
}

static bool validate_workload_text(const char *text, char **error) {
    Workload parsed = {0};
    char err[512] = {0};
    if (workload_load_string(text, "editor", &parsed, err, sizeof(err)) != 0) {
        if (error) {
            *error = g_strdup(err);
        }
        return false;
    }
    workload_free(&parsed);
    if (error) {
        *error = NULL;
    }
    return true;
}

static void update_workload_validation(AppState *app) {
    gchar *text = workload_rows_to_text(app);
    gchar *error = NULL;
    const bool valid = validate_workload_text(text, &error);
    int error_line = 0;
    if (error) {
        (void)sscanf(error, "line %d:", &error_line);
    }
    for (guint i = 0; i < app->workload_rows->len; i++) {
        WorkloadRow *row = g_ptr_array_index(app->workload_rows, i);
        const char *line_error = error_line == (int)i + 1 ? error : "";
        gtk_label_set_text(GTK_LABEL(row->error_label), line_error);
        if (line_error[0]) {
            gtk_widget_add_css_class(row->error_label, "error");
        } else {
            gtk_widget_remove_css_class(row->error_label, "error");
        }
    }
    if (valid) set_status(app, "Workload is valid.", false);
    else set_status(app, error ? error : "Workload is invalid.", true);
    g_free(error);
    g_free(text);
}

static bool save_workload_to_path(AppState *app, const char *path) {
    gchar *contents = workload_rows_to_text(app);
    gchar *validation = NULL;
    if (!validate_workload_text(contents, &validation)) {
        update_workload_validation(app);
        g_free(validation);
        g_free(contents);
        return false;
    }
    GError *error = NULL;
    if (!g_file_set_contents(path, contents, -1, &error)) {
        gchar *message = g_strdup_printf("Could not save workload to %s: %s",
                                         path, error->message);
        set_status(app, message, true);
        g_free(message);
        g_error_free(error);
        g_free(contents);
        return false;
    }
    g_free(app->workload_path);
    app->workload_path = g_strdup(path);
    gchar *message = g_strdup_printf("Saved workload: %s", path);
    set_status(app, message, false);
    g_free(message);
    g_free(contents);
    return true;
}

static int32_t editor_max_pid(AppState *app) {
    int32_t max_pid = 0;
    for (guint i = 0; i < app->workload_rows->len; i++) {
        const WorkloadRow *row = g_ptr_array_index(app->workload_rows, i);
        char *end = NULL;
        const long pid = strtol(row->pid, &end, 10);
        if (end && *end == '\0' && pid > max_pid && pid <= INT32_MAX) {
            max_pid = (int32_t)pid;
        }
    }
    return max_pid;
}

static bool next_workload_pid(AppState *app, int32_t *pid) {
    const int32_t max_pid = editor_max_pid(app);
    if (max_pid == INT32_MAX) {
        set_status(app, "Cannot add another row: the largest PID is already in use.", true);
        return false;
    }
    *pid = max_pid + 1;
    return true;
}

static void add_workload_row(AppState *app, guint position, WorkloadRow *row) {
    if (position >= app->workload_rows->len) {
        g_ptr_array_add(app->workload_rows, row);
    } else {
        g_ptr_array_insert(app->workload_rows, position, row);
    }
}

static guint workload_row_index(AppState *app, const WorkloadRow *row) {
    for (guint i = 0; i < app->workload_rows->len; i++) {
        if (g_ptr_array_index(app->workload_rows, i) == row) return i;
    }
    return app->workload_rows->len;
}

static void workload_entry_changed(GtkEditable *editable, gpointer user_data) {
    AppState *app = user_data;
    WorkloadRow *row = g_object_get_data(G_OBJECT(editable), "workload-row");
    const int field = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(editable), "workload-field"));
    gchar **target = field == 1 ? &row->pid : field == 2 ? &row->arrival :
                     field == 3 ? &row->priority : &row->bursts;
    g_free(*target);
    *target = g_strdup(gtk_editable_get_text(editable));
    update_workload_validation(app);
}

static GtkWidget *workload_entry(AppState *app, WorkloadRow *row, const char *value, int field) {
    GtkWidget *entry = gtk_entry_new();
    gtk_widget_set_size_request(entry, field == 4 ? 250 : 90, -1);
    gtk_editable_set_text(GTK_EDITABLE(entry), value);
    g_object_set_data(G_OBJECT(entry), "workload-row", row);
    g_object_set_data(G_OBJECT(entry), "workload-field", GINT_TO_POINTER(field));
    g_signal_connect(entry, "changed", G_CALLBACK(workload_entry_changed), app);
    return entry;
}

static void rebuild_workload_table(AppState *app) {
    GtkWidget *child = gtk_widget_get_first_child(app->workload_grid);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_grid_remove(GTK_GRID(app->workload_grid), child);
        child = next;
    }
    const char *headers[] = {"PID", "Arrival", "Priority", "CPU, I/O bursts", "Actions"};
    for (int c = 0; c < 5; c++) {
        GtkWidget *header = gtk_label_new(headers[c]);
        gtk_label_set_xalign(GTK_LABEL(header), 0.0f);
        gtk_widget_add_css_class(header, "heading");
        gtk_grid_attach(GTK_GRID(app->workload_grid), header, c, 0, 1, 1);
    }
    for (guint i = 0; i < app->workload_rows->len; i++) {
        WorkloadRow *row = g_ptr_array_index(app->workload_rows, i);
        const int grid_row = (int)(i * 2 + 1);
        gtk_grid_attach(GTK_GRID(app->workload_grid), workload_entry(app, row, row->pid, 1),
                        0, grid_row, 1, 1);
        gtk_grid_attach(GTK_GRID(app->workload_grid), workload_entry(app, row, row->arrival, 2),
                        1, grid_row, 1, 1);
        gtk_grid_attach(GTK_GRID(app->workload_grid), workload_entry(app, row, row->priority, 3),
                        2, grid_row, 1, 1);
        gtk_grid_attach(GTK_GRID(app->workload_grid), workload_entry(app, row, row->bursts, 4),
                        3, grid_row, 1, 1);
        GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        GtkWidget *duplicate = gtk_button_new_with_label("Duplicate");
        GtkWidget *remove = gtk_button_new_with_label("Delete");
        g_object_set_data(G_OBJECT(duplicate), "workload-row", row);
        g_object_set_data(G_OBJECT(remove), "workload-row", row);
        g_signal_connect(duplicate, "clicked", G_CALLBACK(workload_duplicate_row), app);
        g_signal_connect(remove, "clicked", G_CALLBACK(workload_delete_row), app);
        gtk_box_append(GTK_BOX(actions), duplicate);
        gtk_box_append(GTK_BOX(actions), remove);
        gtk_grid_attach(GTK_GRID(app->workload_grid), actions, 4, grid_row, 1, 1);
        row->error_label = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(row->error_label), 0.0f);
        gtk_widget_add_css_class(row->error_label, "error");
        gtk_grid_attach(GTK_GRID(app->workload_grid), row->error_label,
                        0, grid_row + 1, 5, 1);
    }
    update_workload_validation(app);
}

static void workload_add_row(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    int32_t next_pid = 0;
    if (!next_workload_pid(app, &next_pid)) return;
    gchar *pid = g_strdup_printf("%d", next_pid);
    add_workload_row(app, app->workload_rows->len, workload_row_new(pid, "0", "0", "5"));
    rebuild_workload_table(app);
    g_free(pid);
    (void)button;
}

static void workload_duplicate_row(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    WorkloadRow *source = g_object_get_data(G_OBJECT(button), "workload-row");
    if (!source) return;
    const guint index = workload_row_index(app, source);
    int32_t next_pid = 0;
    if (!next_workload_pid(app, &next_pid)) return;
    gchar *pid = g_strdup_printf("%d", next_pid);
    WorkloadRow *copy = workload_row_new(pid, source->arrival, source->priority, source->bursts);
    add_workload_row(app, index + 1, copy);
    rebuild_workload_table(app);
    g_free(pid);
    (void)button;
}

static void workload_delete_row(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    WorkloadRow *row = g_object_get_data(G_OBJECT(button), "workload-row");
    if (!row) return;
    const guint index = workload_row_index(app, row);
    if (index < app->workload_rows->len) {
        g_ptr_array_remove_index(app->workload_rows, index);
        rebuild_workload_table(app);
    }
    (void)button;
}

static void load_workload_text(AppState *app, const char *contents) {
    g_ptr_array_set_size(app->workload_rows, 0);
    gchar **lines = g_strsplit(contents ? contents : "", "\n", -1);
    for (guint i = 0; lines[i] != NULL; i++) {
        gchar *line = g_strstrip(lines[i]);
        if (!*line || line[0] == '#') continue;
        gchar **parts = g_strsplit_set(line, " \t", -1);
        GPtrArray *fields = g_ptr_array_new();
        for (guint j = 0; parts[j] != NULL; j++) {
            if (*parts[j]) g_ptr_array_add(fields, parts[j]);
        }
        gchar *bursts = g_strdup("");
        if (fields->len > 3) {
            GString *burst_text = g_string_new(NULL);
            for (guint j = 3; j < fields->len; j++) {
                if (j > 3) g_string_append_c(burst_text, ' ');
                g_string_append(burst_text, g_ptr_array_index(fields, j));
            }
            g_free(bursts);
            bursts = g_string_free(burst_text, FALSE);
        }
        WorkloadRow *row = workload_row_new(fields->len > 0 ? g_ptr_array_index(fields, 0) : "",
                                            fields->len > 1 ? g_ptr_array_index(fields, 1) : "",
                                            fields->len > 2 ? g_ptr_array_index(fields, 2) : "",
                                            bursts);
        add_workload_row(app, app->workload_rows->len, row);
        g_free(bursts);
        g_ptr_array_free(fields, TRUE);
        g_strfreev(parts);
    }
    g_strfreev(lines);
    rebuild_workload_table(app);
}

static bool load_workload_path(AppState *app, const char *path) {
    gchar *contents = NULL;
    GError *error = NULL;
    if (!g_file_get_contents(path, &contents, NULL, &error)) {
        set_status(app, error->message, true);
        g_error_free(error);
        return false;
    }
    load_workload_text(app, contents);
    g_free(app->workload_path);
    app->workload_path = g_strdup(path);
    g_free(contents);
    return true;
}

static void generation_finished(GObject *source, GAsyncResult *result, gpointer user_data) {
    AppState *app = user_data;
    gchar *stdout_text = NULL;
    gchar *stderr_text = NULL;
    GError *error = NULL;
    const gboolean communicated = g_subprocess_communicate_utf8_finish(
        G_SUBPROCESS(source), result, &stdout_text, &stderr_text, &error);
    app->generating = false;
    if (!communicated) {
        set_status(app, error->message, true);
        g_error_free(error);
    } else if (!g_subprocess_get_successful(G_SUBPROCESS(source))) {
        set_status(app, stderr_text && *stderr_text ? stderr_text : "Workload generation failed.", true);
    } else {
        gchar *current = workload_rows_to_text(app);
        if (g_strcmp0(current, app->generator_snapshot) != 0) {
            set_status(app, "Workload changed while generation was running; generated data was not applied. Generate again to replace it.", true);
        } else if (load_workload_path(app, app->generator_temp)) {
            g_clear_pointer(&app->workload_path, g_free);
            set_status(app, "Generated workload loaded. Save it to keep a copy.", false);
        }
        g_free(current);
    }
    if (app->generator_temp) {
        g_remove(app->generator_temp);
        g_clear_pointer(&app->generator_temp, g_free);
    }
    g_clear_pointer(&app->generator_snapshot, g_free);
    g_free(stdout_text);
    g_free(stderr_text);
}

static void generate_workload_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    if (app->generating) return;
    static const char *const types[] = {"cpu", "io", "mixed", "starvation", "hand"};
    guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(app->generator_type));
    if (selected >= G_N_ELEMENTS(types)) selected = 2;
    gchar *seed = g_strdup_printf("%.0f", gtk_spin_button_get_value(
        GTK_SPIN_BUTTON(app->generator_seed)));
    gchar *count = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(
        GTK_SPIN_BUTTON(app->generator_count)));
    gint fd = -1;
    GError *error = NULL;
    fd = g_file_open_tmp("schedsim-generated-XXXXXX", &app->generator_temp, &error);
    if (fd < 0) {
        set_status(app, error->message, true);
        g_error_free(error);
        g_free(seed);
        g_free(count);
        return;
    }
    if (close(fd) != 0) {
        gchar *message = g_strdup_printf("Could not close the generated workload file: %s",
                                         g_strerror(errno));
        set_status(app, message, true);
        g_free(message);
        g_remove(app->generator_temp);
        g_clear_pointer(&app->generator_temp, g_free);
        g_free(seed);
        g_free(count);
        return;
    }
    app->generator_snapshot = workload_rows_to_text(app);

    gchar *workgen = g_build_filename(app->app_dir, "workgen", "workgen", NULL);
    const gchar *args[] = {
        workgen, "--type", types[selected], "--seed", seed,
        "--count", count, "--out", app->generator_temp, NULL
    };
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_cwd(launcher, app->app_dir);
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, args, &error);
    g_object_unref(launcher);
    if (!process) {
        set_status(app, error->message, true);
        g_error_free(error);
        g_remove(app->generator_temp);
        g_clear_pointer(&app->generator_temp, g_free);
        g_clear_pointer(&app->generator_snapshot, g_free);
        app->generating = false;
    } else {
        app->generating = true;
        set_status(app, "Generating workload asynchronously...", false);
        g_subprocess_communicate_utf8_async(process, NULL, NULL, generation_finished, app);
        g_object_unref(process);
    }
    g_free(workgen);
    g_free(seed);
    g_free(count);
    (void)button;
}

static ProcState parse_state_name(const char *name) {
    for (int i = 0; i <= STATE_TERMINATED; i++) {
        if (g_ascii_strcasecmp(name, proc_state_name((ProcState)i)) == 0) {
            return (ProcState)i;
        }
    }
    return STATE_NEW;
}

static bool get_json_int(JsonObject *object, const char *key, int32_t *value) {
    if (!json_object_has_member(object, key)) {
        return false;
    }
    *value = (int32_t)json_object_get_int_member(object, key);
    return true;
}

static bool get_json_double(JsonObject *object, const char *key, double *value) {
    if (!json_object_has_member(object, key)) {
        return false;
    }
    *value = json_object_get_double_member(object, key);
    return true;
}

static bool parse_required_int(JsonObject *object, const char *key, int32_t *value,
                               char **error_message) {
    if (!get_json_int(object, key, value)) {
        *error_message = g_strdup_printf("Simulation JSON is missing integer field '%s'.", key);
        return false;
    }
    return true;
}

static int parse_document(const char *json, Workload *workload, SimBatch *batch,
                          char **error_message) {
    JsonParser *parser = json_parser_new();
    GError *error = NULL;
    if (!json_parser_load_from_data(parser, json, -1, &error)) {
        *error_message = g_strdup_printf("Could not parse simulator JSON: %s", error->message);
        g_error_free(error);
        g_object_unref(parser);
        return -1;
    }
    JsonNode *root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node)) {
        *error_message = g_strdup("Simulation JSON root must be an object.");
        g_object_unref(parser);
        return -1;
    }
    JsonObject *root = json_node_get_object(root_node);
    if (!json_object_has_member(root, "workload") || !json_object_has_member(root, "results")) {
        *error_message = g_strdup("Simulation JSON must contain workload and results.");
        g_object_unref(parser);
        return -1;
    }

    JsonObject *wl_object = json_object_get_object_member(root, "workload");
    JsonArray *processes = json_object_get_array_member(wl_object, "processes");
    if (!processes) {
        *error_message = g_strdup("Simulation JSON workload has no process list.");
        g_object_unref(parser);
        return -1;
    }
    workload_free(workload);
    memset(workload, 0, sizeof(*workload));
    const char *workload_name = json_object_get_string_member(wl_object, "name");
    const char *workload_source = json_object_get_string_member(wl_object, "source");
    g_strlcpy(workload->name, workload_name ? workload_name : "workload",
              sizeof(workload->name));
    g_strlcpy(workload->source, workload_source ? workload_source : "",
              sizeof(workload->source));
    workload->count = json_array_get_length(processes);
    workload->procs = g_new0(WorkerRecord, workload->count);
    for (guint i = 0; i < workload->count; i++) {
        JsonObject *p = json_array_get_object_element(processes, i);
        if (!p || !get_json_int(p, "pid", &workload->procs[i].workload_pid) ||
            !get_json_int(p, "os_pid", &workload->procs[i].os_pid) ||
            !get_json_int(p, "arrival", &workload->procs[i].arrival) ||
            !get_json_int(p, "priority", &workload->procs[i].priority)) {
            *error_message = g_strdup_printf("Invalid process record at JSON index %u.", i);
            goto fail;
        }
        JsonArray *bursts = json_object_get_array_member(p, "bursts");
        if (!bursts || json_array_get_length(bursts) > MAX_BURSTS) {
            *error_message = g_strdup_printf("Invalid burst list at process index %u.", i);
            goto fail;
        }
        workload->procs[i].burst_count = (int32_t)json_array_get_length(bursts);
        for (guint b = 0; b < json_array_get_length(bursts); b++) {
            workload->procs[i].bursts[b] = (int32_t)json_array_get_int_element(bursts, b);
        }
    }

    JsonArray *results = json_object_get_array_member(root, "results");
    batch->count = results ? json_array_get_length(results) : 0;
    if (batch->count == 0) {
        *error_message = g_strdup("Simulation JSON contains no algorithm results.");
        goto fail;
    }
    batch->results = g_new0(AlgResult, batch->count);
    for (guint a = 0; a < batch->count; a++) {
        JsonObject *result_object = json_array_get_object_element(results, a);
        if (!result_object) {
            *error_message = g_strdup_printf("Invalid result record at JSON index %u.", a);
            goto fail;
        }
        AlgResult *result = &batch->results[a];
        const char *key = json_object_get_string_member(result_object, "alg_id");
        const char *name = json_object_get_string_member(result_object, "name");
        if (!key || !alg_id_from_key(key, &result->alg) || !name) {
            *error_message = g_strdup_printf("Unknown algorithm in result index %u.", a);
            goto fail;
        }
        g_strlcpy(result->name, name, sizeof(result->name));
        JsonObject *summary = json_object_get_object_member(result_object, "summary");
        if (!summary ||
            !parse_required_int(summary, "first_arrival", &result->first_arrival, error_message) ||
            !parse_required_int(summary, "last_completion", &result->last_completion, error_message) ||
            !parse_required_int(summary, "makespan", &result->makespan, error_message) ||
            !parse_required_int(summary, "useful_time", &result->useful_time, error_message) ||
            !parse_required_int(summary, "overhead_time", &result->overhead_time, error_message) ||
            !parse_required_int(summary, "idle_time", &result->idle_time, error_message) ||
            !parse_required_int(summary, "cs_count", &result->cs_count, error_message) ||
            !parse_required_int(summary, "max_waiting", &result->max_waiting, error_message) ||
            !get_json_double(summary, "avg_turnaround", &result->avg_turnaround) ||
            !get_json_double(summary, "avg_waiting", &result->avg_waiting) ||
            !get_json_double(summary, "avg_response", &result->avg_response) ||
            !get_json_double(summary, "throughput", &result->throughput) ||
            !get_json_double(summary, "cpu_util_pct", &result->cpu_util_pct) ||
            !get_json_double(summary, "overhead_pct", &result->overhead_pct) ||
            !get_json_double(summary, "idle_pct", &result->idle_pct)) {
            if (!*error_message) {
                *error_message = g_strdup_printf("Incomplete metrics for algorithm %s.", name);
            }
            goto fail;
        }
        result->has_pred_error = json_object_get_boolean_member(summary, "has_pred_error");
        if (result->has_pred_error) {
            (void)get_json_double(summary, "mae_pred_error", &result->mae_pred_error);
        }

        JsonArray *metrics = json_object_get_array_member(result_object, "processes");
        result->proc_count = metrics ? json_array_get_length(metrics) : 0;
        result->proc_metrics = g_new0(ProcMetrics, result->proc_count);
        for (guint i = 0; i < result->proc_count; i++) {
            JsonObject *m = json_array_get_object_element(metrics, i);
            ProcMetrics *out = &result->proc_metrics[i];
            if (!m || !get_json_int(m, "pid", &out->pid) ||
                !get_json_int(m, "os_pid", &out->os_pid) ||
                !get_json_int(m, "arrival", &out->arrival) ||
                !get_json_int(m, "priority", &out->base_priority) ||
                !get_json_int(m, "total_cpu", &out->total_cpu) ||
                !get_json_int(m, "total_io", &out->total_io) ||
                !get_json_int(m, "first_exec", &out->first_exec) ||
                !get_json_int(m, "completion", &out->completion) ||
                !get_json_int(m, "turnaround", &out->turnaround) ||
                !get_json_int(m, "waiting", &out->waiting) ||
                !get_json_int(m, "response", &out->response) ||
                !get_json_int(m, "context_switches", &out->context_switches)) {
                *error_message = g_strdup_printf("Invalid process metrics at index %u.", i);
                goto fail;
            }
        }

        JsonArray *segments = json_object_get_array_member(result_object, "gantt");
        result->seg_count = segments ? json_array_get_length(segments) : 0;
        result->seg_cap = result->seg_count;
        result->segments = g_new0(GanttSeg, result->seg_count);
        for (guint i = 0; i < result->seg_count; i++) {
            JsonObject *s = json_array_get_object_element(segments, i);
            const char *kind = s ? json_object_get_string_member(s, "kind") : NULL;
            if (!s || !kind || !get_json_int(s, "pid", &result->segments[i].pid) ||
                !get_json_int(s, "start", &result->segments[i].start) ||
                !get_json_int(s, "end", &result->segments[i].end) ||
                !get_json_int(s, "queue", &result->segments[i].queue_level) ||
                !get_json_int(s, "burst_idx", &result->segments[i].burst_idx)) {
                *error_message = g_strdup_printf("Invalid Gantt segment at index %u.", i);
                goto fail;
            }
            if (strcmp(kind, "cpu") == 0) result->segments[i].kind = SEG_CPU;
            else if (strcmp(kind, "cs") == 0) result->segments[i].kind = SEG_CS;
            else if (strcmp(kind, "idle") == 0) result->segments[i].kind = SEG_IDLE;
            else {
                *error_message = g_strdup_printf("Unknown Gantt segment kind '%s'.", kind);
                goto fail;
            }
        }

        JsonArray *transitions = json_object_get_array_member(result_object, "transitions");
        result->trans_count = transitions ? json_array_get_length(transitions) : 0;
        result->trans_cap = result->trans_count;
        result->transitions = g_new0(StateEvent, result->trans_count);
        for (guint i = 0; i < result->trans_count; i++) {
            JsonObject *e = json_array_get_object_element(transitions, i);
            const char *from = e ? json_object_get_string_member(e, "from") : NULL;
            const char *to = e ? json_object_get_string_member(e, "to") : NULL;
            const char *reason = e ? json_object_get_string_member(e, "reason") : NULL;
            if (!e || !from || !to ||
                !get_json_int(e, "t", &result->transitions[i].time) ||
                !get_json_int(e, "pid", &result->transitions[i].pid) ||
                !get_json_int(e, "queue", &result->transitions[i].queue_level) ||
                !get_json_int(e, "eff_prio", &result->transitions[i].eff_priority)) {
                *error_message = g_strdup_printf("Invalid process transition at index %u.", i);
                goto fail;
            }
            result->transitions[i].from = parse_state_name(from);
            result->transitions[i].to = parse_state_name(to);
            g_strlcpy(result->transitions[i].reason, reason ? reason : "",
                      sizeof(result->transitions[i].reason));
        }

        JsonArray *predictions = json_object_get_array_member(result_object, "predictions");
        result->pred_count = predictions ? json_array_get_length(predictions) : 0;
        result->pred_cap = result->pred_count;
        result->preds = g_new0(BurstPred, result->pred_count);
        for (guint i = 0; i < result->pred_count; i++) {
            JsonObject *p = json_array_get_object_element(predictions, i);
            BurstPred *out = &result->preds[i];
            if (!p || !get_json_int(p, "pid", &out->pid) ||
                !get_json_int(p, "burst_idx", &out->burst_idx) ||
                !get_json_int(p, "actual", &out->actual) ||
                !get_json_double(p, "predicted", &out->predicted) ||
                !get_json_double(p, "abs_error", &out->abs_error) ||
                !get_json_double(p, "next_tau", &out->next_tau)) {
                *error_message = g_strdup_printf("Invalid burst prediction at index %u.", i);
                goto fail;
            }
        }
    }
    g_object_unref(parser);
    return 0;

fail:
    workload_free(workload);
    free_gui_batch(batch);
    g_object_unref(parser);
    return -1;
}

static void update_process_text(AppState *app) {
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(app->process_view);
    GString *text = g_string_new("Process metrics and state transitions\n");
    g_string_append(text, "Each line gives an exact simulated time and the engine-recorded state change.\n\n");
    for (size_t a = 0; a < app->batch.count; a++) {
        const AlgResult *result = &app->batch.results[a];
        g_string_append_printf(text, "%s\n", result->name);
        g_string_append(text, "PID  CPU  IO   First  Done  Turn  Wait  Resp  CS-in\n");
        for (size_t i = 0; i < result->proc_count; i++) {
            const ProcMetrics *m = &result->proc_metrics[i];
            g_string_append_printf(text,
                                   "P%-3d %-4d %-4d %-6d %-5d %-5d %-5d %-5d %-5d\n",
                                   m->pid, m->total_cpu, m->total_io, m->first_exec,
                                   m->completion, m->turnaround, m->waiting,
                                   m->response, m->context_switches);
        }
        g_string_append(text, "Transitions: ");
        bool first = true;
        for (size_t i = 0; i < result->trans_count; i++) {
            const StateEvent *event = &result->transitions[i];
            g_string_append_printf(text, "%s t=%d P%d %s->%s (%s)",
                                   first ? "" : " | ", event->time, event->pid,
                                   proc_state_name(event->from), proc_state_name(event->to),
                                   event->reason);
            first = false;
        }
        g_string_append(text, "\nBurst predictions: ");
        first = true;
        for (size_t i = 0; i < result->pred_count; i++) {
            const BurstPred *prediction = &result->preds[i];
            g_string_append_printf(text, "%sP%d B%d predicted %.2f actual %d error %.2f",
                                   first ? "" : " | ", prediction->pid,
                                   prediction->burst_idx, prediction->predicted,
                                   prediction->actual, prediction->abs_error);
            first = false;
        }
        g_string_append(text, "\n\n");
    }
    gtk_text_buffer_set_text(buffer, text->str, (gint)text->len);
    g_string_free(text, TRUE);
    int32_t first = app->batch.count ? app->batch.results[0].first_arrival : 0;
    int32_t last = 0;
    for (size_t i = 0; i < app->batch.count; i++) {
        if (app->batch.results[i].last_completion > last) last = app->batch.results[i].last_completion;
    }
    const int width = (int)fmin(18000.0, 170.0 + (double)(last - first) * 12.0);
    const int height = (int)fmax(180.0, 48.0 +
                                 (double)(app->batch.count * app->workload.count) * 29.0);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(app->process_area), width);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(app->process_area), height);
    gtk_widget_queue_draw(app->process_area);
}

static double compare_value(const AlgResult *result, int column) {
    switch (column) {
        case 1: return result->avg_waiting;
        case 2: return result->avg_turnaround;
        case 3: return result->avg_response;
        case 4: return result->throughput;
        case 5: return result->cpu_util_pct;
        case 6: return (double)result->max_waiting;
        default: return 0.0;
    }
}

static AppState *compare_sort_app;
static int compare_sort_col;
static bool compare_sort_desc;

static int compare_result_indices(const void *left, const void *right) {
    const size_t a = *(const size_t *)left;
    const size_t b = *(const size_t *)right;
    const double av = compare_value(&compare_sort_app->batch.results[a], compare_sort_col);
    const double bv = compare_value(&compare_sort_app->batch.results[b], compare_sort_col);
    int cmp = av < bv ? -1 : (av > bv ? 1 : 0);
    if ((compare_sort_col == 4 || compare_sort_col == 5) != compare_sort_desc) {
        cmp = -cmp;
    }
    return cmp;
}

static void compare_heading_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    const int column = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "column"));
    if (app->sort_by == column) {
        app->sort_descending = !app->sort_descending;
    } else {
        app->sort_by = column;
        app->sort_descending = false;
    }
    rebuild_compare_table(app);
}

static void rebuild_compare_table(AppState *app) {
    GtkWidget *child = gtk_widget_get_first_child(app->compare_grid);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_grid_remove(GTK_GRID(app->compare_grid), child);
        child = next;
    }
    if (app->batch.count == 0) {
        GtkWidget *empty = gtk_label_new(
            "Run a simulation to compare scheduling algorithms and metrics.");
        gtk_label_set_wrap(GTK_LABEL(empty), TRUE);
        gtk_widget_add_css_class(empty, "dim-label");
        gtk_widget_set_margin_top(empty, 24);
        gtk_widget_set_margin_bottom(empty, 24);
        gtk_widget_set_halign(empty, GTK_ALIGN_CENTER);
        gtk_grid_attach(GTK_GRID(app->compare_grid), empty, 0, 0, 7, 1);
        return;
    }
    const char *headings[] = {
        "Algorithm", "Avg waiting", "Avg turnaround", "Avg response",
        "Throughput", "CPU util %", "Max waiting"
    };
    for (int c = 0; c < 7; c++) {
        GtkWidget *button = gtk_button_new_with_label(headings[c]);
        gtk_widget_add_css_class(button, "flat");
        g_object_set_data(G_OBJECT(button), "column", GINT_TO_POINTER(c));
        if (c > 0) {
            g_signal_connect(button, "clicked", G_CALLBACK(compare_heading_clicked), app);
        }
        gtk_grid_attach(GTK_GRID(app->compare_grid), button, c, 0, 1, 1);
    }

    size_t order[ALG_COUNT];
    for (size_t i = 0; i < app->batch.count; i++) order[i] = i;
    compare_sort_app = app;
    compare_sort_col = app->sort_by;
    compare_sort_desc = app->sort_descending;
    if (app->batch.count > 1 && app->sort_by > 0) {
        qsort(order, app->batch.count, sizeof(order[0]), compare_result_indices);
    }
    double best[7] = {0};
    for (int c = 1; c < 7; c++) {
        best[c] = compare_value(&app->batch.results[0], c);
        for (size_t i = 1; i < app->batch.count; i++) {
            const double value = compare_value(&app->batch.results[i], c);
            if ((c == 4 || c == 5) ? value > best[c] : value < best[c]) best[c] = value;
        }
    }

    for (size_t row = 0; row < app->batch.count; row++) {
        const AlgResult *result = &app->batch.results[order[row]];
        const double values[6] = {
            result->avg_waiting, result->avg_turnaround, result->avg_response,
            result->throughput, result->cpu_util_pct, (double)result->max_waiting
        };
        GtkWidget *label = gtk_label_new(result->name);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_grid_attach(GTK_GRID(app->compare_grid), label, 0, (gint)row + 1, 1, 1);
        for (int c = 1; c < 7; c++) {
            gchar *value = c == 6 ? g_strdup_printf("%.0f", values[c - 1])
                                  : (c == 4 || c == 5
                                         ? g_strdup_printf("%.2f", values[c - 1])
                                         : g_strdup_printf("%.2f", values[c - 1]));
            if (fabs(values[c - 1] - best[c]) < 0.00001) {
                gchar *marked = g_strdup_printf("* %s", value);
                g_free(value);
                value = marked;
            }
            label = gtk_label_new(value);
            gtk_label_set_xalign(GTK_LABEL(label), 1.0f);
            gtk_widget_add_css_class(label, "monospace");
            gtk_grid_attach(GTK_GRID(app->compare_grid), label, c, (gint)row + 1, 1, 1);
            g_free(value);
        }
    }
}

static bool style_is_dark(void) {
    return adw_style_manager_get_dark(adw_style_manager_get_default());
}

static void draw_timeline(GtkDrawingArea *area, cairo_t *cr, int width, int height,
                          gpointer user_data) {
    AppState *app = user_data;
    chart_draw_gantt(cr, &app->batch, gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->timeline_scale)),
                     app->cursor_time, (double)width, (double)height, style_is_dark());
    (void)area;
}

static void timeline_hover(GtkEventControllerMotion *controller, double x, double y,
                           gpointer user_data) {
    AppState *app = user_data;
    const double scale = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->timeline_scale));
    const int32_t first = app->batch.count ? app->batch.results[0].first_arrival : 0;
    if (app->batch.count == 0 || y < 43.0 || x < 96.0) {
        gtk_widget_set_tooltip_text(app->timeline_area, NULL);
        return;
    }
    const size_t algorithm = (size_t)((y - 43.0) / 54.0);
    if (algorithm >= app->batch.count) {
        gtk_widget_set_tooltip_text(app->timeline_area, NULL);
        return;
    }
    const double time = (double)first + (x - 96.0) / scale;
    const AlgResult *result = &app->batch.results[algorithm];
    for (size_t i = 0; i < result->seg_count; i++) {
        const GanttSeg *segment = &result->segments[i];
        if (time >= segment->start && time < segment->end) {
            const char *kind = segment->kind == SEG_CPU ? "CPU" :
                               segment->kind == SEG_CS ? "Context switch" : "Idle";
            gchar *tip = segment->kind == SEG_CPU
                             ? g_strdup_printf("%s | P%d | [%d, %d) | burst %d",
                                               result->name, segment->pid, segment->start,
                                               segment->end, segment->burst_idx + 1)
                             : (segment->kind == SEG_CS
                                    ? g_strdup_printf("%s | switch to P%d | [%d, %d)",
                                                      result->name, segment->pid,
                                                      segment->start, segment->end)
                                    : g_strdup_printf("%s | %s | [%d, %d)",
                                                      result->name, kind,
                                                      segment->start, segment->end));
            gtk_widget_set_tooltip_text(app->timeline_area, tip);
            g_free(tip);
            return;
        }
    }
    gtk_widget_set_tooltip_text(app->timeline_area, NULL);
    (void)controller;
}

static void draw_comparison(GtkDrawingArea *area, cairo_t *cr, int width, int height,
                            gpointer user_data) {
    AppState *app = user_data;
    chart_draw_comparison(cr, &app->batch, (double)width, (double)height, style_is_dark());
    (void)area;
}

static void draw_process_states(GtkDrawingArea *area, cairo_t *cr, int width, int height,
                                gpointer user_data) {
    AppState *app = user_data;
    chart_draw_process_states(cr, &app->workload, &app->batch,
                              (double)width, (double)height, style_is_dark());
    (void)area;
}

static void update_timeline(AppState *app) {
    const int32_t first = app->batch.count ? app->batch.results[0].first_arrival : 0;
    int32_t last = 0;
    for (size_t i = 0; i < app->batch.count; i++) {
        if (app->batch.results[i].last_completion > last) last = app->batch.results[i].last_completion;
    }
    const double scale = gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->timeline_scale));
    const int content_width = (int)fmin(20000.0, 120.0 + (double)(last - first) * scale);
    const int content_height = (int)fmax(180.0, 75.0 + (double)app->batch.count * 54.0);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(app->timeline_area), content_width);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(app->timeline_area), content_height);
    gtk_widget_queue_draw(app->timeline_area);

    if (app->batch.count == 0) {
        gtk_label_set_text(GTK_LABEL(app->timeline_state), "Run a simulation to inspect process states.");
        return;
    }
    guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(app->timeline_algorithm));
    if (selected >= app->batch.count) selected = 0;
    const AlgResult *result = &app->batch.results[selected];
    ProcState *states = g_new0(ProcState, app->workload.count);
    for (size_t i = 0; i < app->workload.count; i++) states[i] = STATE_NEW;
    for (size_t i = 0; i < result->trans_count; i++) {
        const StateEvent *event = &result->transitions[i];
        if (event->time > app->cursor_time) break;
        for (size_t p = 0; p < app->workload.count; p++) {
            if (app->workload.procs[p].workload_pid == event->pid) {
                states[p] = event->to;
                break;
            }
        }
    }
    int running_pid = -1;
    for (size_t i = 0; i < result->seg_count; i++) {
        const GanttSeg *segment = &result->segments[i];
        if (segment->kind == SEG_CPU && segment->start <= app->cursor_time &&
            app->cursor_time < segment->end) {
            running_pid = segment->pid;
            break;
        }
    }
    GString *ready[MAX_MLFQ_Q + 1];
    for (size_t q = 0; q <= MAX_MLFQ_Q; q++) ready[q] = g_string_new(NULL);
    GString *waiting = g_string_new(NULL);
    GString *finished = g_string_new(NULL);
    for (size_t p = 0; p < app->workload.count; p++) {
        GString *target = states[p] == STATE_WAITING ? waiting :
                          (states[p] == STATE_TERMINATED ? finished : NULL);
        if (target) {
            if (target->len) g_string_append(target, ", ");
            g_string_append_printf(target, "P%d", app->workload.procs[p].workload_pid);
        } else if (states[p] == STATE_READY) {
            int queue = -1;
            for (size_t i = 0; i < result->trans_count; i++) {
                const StateEvent *event = &result->transitions[i];
                if (event->time > app->cursor_time) break;
                if (event->pid == app->workload.procs[p].workload_pid) {
                    queue = event->queue_level;
                }
            }
            const size_t bucket = queue >= 0 && queue < MAX_MLFQ_Q
                                     ? (size_t)queue : MAX_MLFQ_Q;
            if (ready[bucket]->len) g_string_append(ready[bucket], ", ");
            g_string_append_printf(ready[bucket], "P%d",
                                   app->workload.procs[p].workload_pid);
        }
    }
    GString *ready_text = g_string_new(NULL);
    for (size_t q = 0; q <= MAX_MLFQ_Q; q++) {
        if (!ready[q]->len) continue;
        if (ready_text->len) g_string_append(ready_text, " | ");
        if (q < MAX_MLFQ_Q) g_string_append_printf(ready_text, "Q%zu: ", q);
        g_string_append(ready_text, ready[q]->str);
    }
    gchar *running = running_pid >= 0 ? g_strdup_printf("P%d", running_pid) : g_strdup("none");
    gchar *message = g_strdup_printf("t=%d | Running: %s | Ready: %s | I/O: %s | Finished: %s",
                                     app->cursor_time, running,
                                     ready_text->len ? ready_text->str : "none",
                                     waiting->len ? waiting->str : "none",
                                     finished->len ? finished->str : "none");
    gtk_label_set_text(GTK_LABEL(app->timeline_state), message);
    g_free(running);
    g_free(message);
    g_string_free(ready_text, TRUE);
    for (size_t q = 0; q <= MAX_MLFQ_Q; q++) g_string_free(ready[q], TRUE);
    g_string_free(waiting, TRUE);
    g_string_free(finished, TRUE);
    g_free(states);
}

static gboolean playback_tick(gpointer user_data) {
    AppState *app = user_data;
    int32_t last = 0;
    for (size_t i = 0; i < app->batch.count; i++) {
        if (app->batch.results[i].last_completion > last) last = app->batch.results[i].last_completion;
    }
    if (app->cursor_time >= last) {
        app->timer_id = 0;
        return G_SOURCE_REMOVE;
    }
    app->cursor_time++;
    update_timeline(app);
    return G_SOURCE_CONTINUE;
}

static void stop_playback(AppState *app) {
    if (app->timer_id != 0) {
        g_source_remove(app->timer_id);
        app->timer_id = 0;
    }
}

static void playback_play(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    if (app->batch.count == 0) {
        set_status(app, "Run a simulation before starting timeline playback.", true);
        return;
    }
    stop_playback(app);
    guint interval = (guint)gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->timeline_speed));
    app->timer_id = g_timeout_add(MAX(interval, 20U), playback_tick, app);
    (void)button;
}

static void playback_pause(GtkButton *button, gpointer user_data) {
    stop_playback(user_data);
    (void)button;
}

static void playback_step(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    stop_playback(app);
    int32_t last = 0;
    for (size_t i = 0; i < app->batch.count; i++) {
        if (app->batch.results[i].last_completion > last) last = app->batch.results[i].last_completion;
    }
    if (app->batch.count && app->cursor_time < last) {
        app->cursor_time++;
        update_timeline(app);
    }
    (void)button;
}

static void on_scale_changed(GtkSpinButton *spin, gpointer user_data) {
    update_timeline(user_data);
    (void)spin;
}

static void on_timeline_algorithm_changed(GObject *object, GParamSpec *property,
                                          gpointer user_data) {
    update_timeline(user_data);
    (void)object;
    (void)property;
}

static void fit_timeline_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    const int32_t first = app->batch.count ? app->batch.results[0].first_arrival : 0;
    int32_t last = 0;
    for (size_t i = 0; i < app->batch.count; i++) {
        if (app->batch.results[i].last_completion > last) last = app->batch.results[i].last_completion;
    }
    GtkWidget *scroll = gtk_widget_get_parent(app->timeline_area);
    const int available = gtk_widget_get_width(scroll) - 130;
    if (last > first && available > 0) {
        const double scale = (double)available / (double)(last - first);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->timeline_scale), fmax(2.0, fmin(80.0, scale)));
    }
    (void)button;
}

static void on_simulation_finished(GObject *source, GAsyncResult *result, gpointer user_data) {
    AppState *app = user_data;
    gchar *stdout_text = NULL;
    gchar *stderr_text = NULL;
    GError *error = NULL;
    gboolean communicated = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result,
                                                                  &stdout_text, &stderr_text,
                                                                  &error);
    app->running = false;
    set_run_buttons_sensitive(app, TRUE);
    if (app->temporary_workload) {
        g_remove(app->temporary_workload);
        g_clear_pointer(&app->temporary_workload, g_free);
    }
    if (!communicated) {
        set_status(app, error->message, true);
        g_error_free(error);
        g_free(stdout_text);
        g_free(stderr_text);
        if (app->smoke_test) {
            app->smoke_failed = true;
            g_application_quit(G_APPLICATION(app->application));
        }
        return;
    }
    if (!g_subprocess_get_successful(G_SUBPROCESS(source))) {
        gchar *message = g_strdup_printf("schedsim failed: %s",
                                         stderr_text && *stderr_text ? stderr_text : "No error details.");
        set_status(app, message, true);
        g_free(message);
        g_free(stdout_text);
        g_free(stderr_text);
        if (app->smoke_test) {
            app->smoke_failed = true;
            g_application_quit(G_APPLICATION(app->application));
        }
        return;
    }

    char *parse_error = NULL;
    Workload parsed_workload = {0};
    SimBatch parsed_batch = {0};
    if (parse_document(stdout_text, &parsed_workload, &parsed_batch, &parse_error) != 0) {
        set_status(app, parse_error ? parse_error : "Could not load simulation results.", true);
        g_free(parse_error);
        g_free(stdout_text);
        g_free(stderr_text);
        if (app->smoke_test) {
            app->smoke_failed = true;
            g_application_quit(G_APPLICATION(app->application));
        }
        return;
    }
    workload_free(&app->workload);
    free_gui_batch(&app->batch);
    app->workload = parsed_workload;
    app->batch = parsed_batch;
    GtkStringList *algorithm_names = gtk_string_list_new(NULL);
    for (size_t i = 0; i < app->batch.count; i++) {
        gtk_string_list_append(algorithm_names, app->batch.results[i].name);
    }
    gtk_drop_down_set_model(GTK_DROP_DOWN(app->timeline_algorithm),
                            G_LIST_MODEL(algorithm_names));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->timeline_algorithm), 0);
    g_object_unref(algorithm_names);
    g_free(app->raw_json);
    app->raw_json = g_strdup(stdout_text);
    app->cursor_time = app->batch.results[0].first_arrival;
    update_process_text(app);
    rebuild_compare_table(app);
    update_timeline(app);
    gtk_widget_queue_draw(app->comparison_area);
    set_status(app, "Simulation completed. Results came from the schedsim engine.", false);
    if (app->smoke_test) {
        g_print("GUI smoke test: parsed %zu algorithm results for %zu processes.\n",
                app->batch.count, app->workload.count);
        g_application_quit(G_APPLICATION(app->application));
    }
    g_free(stdout_text);
    g_free(stderr_text);
}

static void append_arg(GPtrArray *args, const char *value) {
    g_ptr_array_add(args, g_strdup(value));
}

static gchar *selected_algorithms(AppState *app) {
    GString *algorithms = g_string_new(NULL);
    for (int i = 0; i < ALG_COUNT; i++) {
        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(app->algorithm_checks[i]))) {
            if (algorithms->len) g_string_append_c(algorithms, ',');
            g_string_append(algorithms, alg_id_key((AlgId)i));
        }
    }
    return g_string_free(algorithms, FALSE);
}

static bool prepare_temporary_workload(AppState *app) {
    gchar *contents = workload_rows_to_text(app);
    char *validation = NULL;
    if (!validate_workload_text(contents, &validation)) {
        set_status(app, validation ? validation : "Workload is invalid.", true);
        update_workload_validation(app);
        g_free(validation);
        g_free(contents);
        return false;
    }
    gint fd = -1;
    gchar *path = NULL;
    GError *error = NULL;
    fd = g_file_open_tmp("schedsim-workload-XXXXXX", &path, &error);
    if (fd < 0) {
        set_status(app, error->message, true);
        g_error_free(error);
        g_free(contents);
        return false;
    }
    if (close(fd) != 0) {
        gchar *message = g_strdup_printf("Could not close the temporary workload: %s",
                                         g_strerror(errno));
        set_status(app, message, true);
        g_free(message);
        g_remove(path);
        g_free(path);
        g_free(contents);
        return false;
    }
    if (!g_file_set_contents(path, contents, -1, &error)) {
        set_status(app, error->message, true);
        g_error_free(error);
        g_remove(path);
        g_free(path);
        g_free(contents);
        return false;
    }
    g_free(contents);
    app->temporary_workload = path;
    return true;
}

static void run_simulation(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    if (app->running) return;
    gchar *algorithms = selected_algorithms(app);
    if (!algorithms || !*algorithms) {
        set_status(app, "Select at least one scheduling algorithm.", true);
        g_free(algorithms);
        return;
    }
    if (!prepare_temporary_workload(app)) {
        g_free(algorithms);
        return;
    }

    GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
    gchar *schedsim = g_build_filename(app->app_dir, "schedsim", NULL);
    gchar *worker = g_build_filename(app->app_dir, "worker", NULL);
    append_arg(args, schedsim);
    append_arg(args, "--file");
    append_arg(args, app->temporary_workload);
    append_arg(args, "--worker-bin");
    append_arg(args, worker);
    append_arg(args, "--alg");
    append_arg(args, algorithms);

    gchar *value = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->cs_spin)));
    append_arg(args, "--cs"); append_arg(args, value); g_free(value);
    value = g_strdup_printf("%.3f", gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->alpha_spin)));
    append_arg(args, "--alpha"); append_arg(args, value); g_free(value);
    value = g_strdup_printf("%.3f", gtk_spin_button_get_value(GTK_SPIN_BUTTON(app->tau0_spin)));
    append_arg(args, "--tau0"); append_arg(args, value); g_free(value);
    value = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->aging_spin)));
    append_arg(args, "--aging"); append_arg(args, value); g_free(value);
    value = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->quantum_spin)));
    append_arg(args, "--quantum"); append_arg(args, value); g_free(value);
    value = g_strdup_printf("%d", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app->mlfq_boost_spin)));
    append_arg(args, "--mlfq-boost"); append_arg(args, value); g_free(value);
    const gchar *quanta = gtk_editable_get_text(GTK_EDITABLE(app->mlfq_quanta_entry));
    append_arg(args, "--mlfq-quanta"); append_arg(args, quanta);
    append_arg(args, "--format"); append_arg(args, "json");
    g_ptr_array_add(args, NULL);

    GError *error = NULL;
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_cwd(launcher, app->app_dir);
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher,
                                                        (const gchar *const *)args->pdata,
                                                        &error);
    g_object_unref(launcher);
    if (!process) {
        set_status(app, error->message, true);
        g_error_free(error);
        g_ptr_array_unref(args);
        g_free(schedsim);
        g_free(worker);
        g_free(algorithms);
        g_remove(app->temporary_workload);
        g_clear_pointer(&app->temporary_workload, g_free);
        if (app->smoke_test) {
            app->smoke_failed = true;
            g_application_quit(G_APPLICATION(app->application));
        }
        return;
    }
    app->running = true;
    set_run_buttons_sensitive(app, FALSE);
    set_status(app, "Running schedsim asynchronously...", false);
    g_subprocess_communicate_utf8_async(process, NULL, NULL, on_simulation_finished, app);
    g_ptr_array_unref(args);
    g_object_unref(process);
    g_free(schedsim);
    g_free(worker);
    g_free(algorithms);
    (void)button;
}

static gboolean smoke_run_simulation(gpointer user_data) {
    AppState *app = user_data;
    run_simulation(NULL, app);
    return G_SOURCE_REMOVE;
}

static void file_action_response(GtkNativeDialog *dialog, gint response, gpointer user_data) {
    FileActionContext *context = user_data;
    AppState *app = context->app;
    if (response == GTK_RESPONSE_ACCEPT) {
        GFile *file = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        gchar *path = file ? g_file_get_path(file) : NULL;
        if (!path) {
            set_status(app, "The selected location is not a local filesystem path.", true);
        } else {
            switch (context->action) {
                case FILE_OPEN_WORKLOAD:
                    load_workload_path(app, path);
                    break;
                case FILE_SAVE_WORKLOAD:
                    (void)save_workload_to_path(app, path);
                    break;
                case FILE_EXPORT_JSON:
                    if (app->raw_json) {
                        GError *json_error = NULL;
                        if (!g_file_set_contents(path, app->raw_json, -1, &json_error)) {
                            set_status(app, json_error->message, true);
                            g_error_free(json_error);
                        } else {
                            set_status(app, "Raw simulation JSON exported.", false);
                        }
                    } else {
                        set_status(app, "Run a simulation before exporting raw JSON.", true);
                    }
                    break;
                case FILE_EXPORT_SUMMARY:
                case FILE_EXPORT_PROCESSES: {
                    FILE *fp = fopen(path, "w");
                    if (!fp) {
                        gchar *message = g_strdup_printf("Could not create CSV: %s", g_strerror(errno));
                        set_status(app, message, true);
                        g_free(message);
                    } else {
                        const int rc = context->action == FILE_EXPORT_SUMMARY
                                           ? export_summary_csv(fp, &app->batch)
                                           : export_processes_csv(fp, &app->batch);
                        if (fclose(fp) != 0 || rc != 0) {
                            set_status(app, "CSV export failed while writing the file.", true);
                        } else {
                            set_status(app, "CSV export completed.", false);
                        }
                    }
                    break;
                }
                case FILE_EXPORT_GANTT:
                    if (chart_write_gantt_png(&app->batch, path, 1800, 560) != 0) {
                        set_status(app, "Could not render the Gantt PNG.", true);
                    } else {
                        set_status(app, "Gantt PNG exported.", false);
                    }
                    break;
                case FILE_EXPORT_COMPARE:
                    if (chart_write_comparison_png(&app->batch, path, 1400, 600) != 0) {
                        set_status(app, "Could not render the comparison PNG.", true);
                    } else {
                        set_status(app, "Comparison PNG exported.", false);
                    }
                    break;
            }
        }
        g_free(path);
        if (file) g_object_unref(file);
    }
    g_object_unref(dialog);
    g_free(context);
}

static void show_file_dialog(AppState *app, FileAction action, GtkFileChooserAction chooser_action,
                             const char *title, const char *suggested_name) {
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new(title, GTK_WINDOW(app->window),
                                                               chooser_action, "Select", "Cancel");
    if (suggested_name) {
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), suggested_name);
    }
    FileActionContext *context = g_new0(FileActionContext, 1);
    context->app = app;
    context->action = action;
    g_signal_connect(dialog, "response", G_CALLBACK(file_action_response), context);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dialog));
}

static void save_workload_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    if (app->workload_path) {
        (void)save_workload_to_path(app, app->workload_path);
    } else {
        show_file_dialog(app, FILE_SAVE_WORKLOAD, GTK_FILE_CHOOSER_ACTION_SAVE,
                         "Save workload", "workload.txt");
    }
    (void)button;
}

static void open_workload_clicked(GtkButton *button, gpointer user_data) {
    show_file_dialog(user_data, FILE_OPEN_WORKLOAD, GTK_FILE_CHOOSER_ACTION_OPEN,
                     "Open workload", NULL);
    (void)button;
}

static void open_sample_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    gchar *path = g_build_filename(app->app_dir, "workloads", "hand_calc.txt", NULL);
    load_workload_path(app, path);
    g_free(path);
    (void)button;
}

static void validate_clicked(GtkButton *button, gpointer user_data) {
    update_workload_validation(user_data);
    (void)button;
}

static void export_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    FileAction action = (FileAction)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "action"));
    if (app->batch.count == 0 && action != FILE_EXPORT_JSON) {
        set_status(app, "Run a simulation before exporting results.", true);
        return;
    }
    const char *filename = action == FILE_EXPORT_JSON ? "simulation.json" :
                           action == FILE_EXPORT_SUMMARY ? "summary.csv" :
                           action == FILE_EXPORT_PROCESSES ? "processes.csv" :
                           action == FILE_EXPORT_GANTT ? "gantt.png" : "comparison.png";
    GtkFileChooserAction chooser_action = action == FILE_EXPORT_JSON ||
                                          action == FILE_EXPORT_SUMMARY ||
                                          action == FILE_EXPORT_PROCESSES ||
                                          action == FILE_EXPORT_GANTT ||
                                          action == FILE_EXPORT_COMPARE
                                              ? GTK_FILE_CHOOSER_ACTION_SAVE
                                              : GTK_FILE_CHOOSER_ACTION_OPEN;
    if (action == FILE_EXPORT_JSON && !app->raw_json) {
        set_status(app, "Run a simulation before exporting raw JSON.", true);
        return;
    }
    show_file_dialog(app, action, chooser_action, "Export simulation data", filename);
}

static void tuning_finished(GObject *source, GAsyncResult *result, gpointer user_data) {
    AppState *app = user_data;
    gchar *stdout_text = NULL;
    gchar *stderr_text = NULL;
    GError *error = NULL;
    gboolean communicated = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result,
                                                                  &stdout_text, &stderr_text,
                                                                  &error);
    if (!communicated) {
        set_tuning_status(app, error->message, TRUE);
        set_tuning_empty_state(app, "Charts will appear here after a successful study run.");
        g_error_free(error);
    } else if (!g_subprocess_get_successful(G_SUBPROCESS(source))) {
        set_tuning_status(app,
                          stderr_text && *stderr_text ? stderr_text : "Study generation failed.",
                          TRUE);
        set_tuning_empty_state(app, "Charts will appear here after a successful study run.");
    } else {
        set_tuning_status(app,
                          stdout_text && *stdout_text ? stdout_text : "Study outputs written to reports/",
                          FALSE);
        gchar *image = g_build_filename(app->app_dir, "reports", "rr-study.png", NULL);
        gchar *mlfq_image = g_build_filename(app->app_dir, "reports", "mlfq-study.png", NULL);
        if (g_file_test(image, G_FILE_TEST_EXISTS) &&
            g_file_test(mlfq_image, G_FILE_TEST_EXISTS)) {
            gtk_picture_set_filename(GTK_PICTURE(app->tuning_picture), image);
            gtk_picture_set_filename(GTK_PICTURE(app->tuning_mlfq_picture), mlfq_image);
            gtk_widget_set_visible(app->tuning_empty_state, FALSE);
            gtk_widget_set_visible(app->tuning_picture, TRUE);
            gtk_widget_set_visible(app->tuning_mlfq_picture, TRUE);
        } else {
            set_tuning_status(app, "Study completed, but its chart files were not created.", TRUE);
            set_tuning_empty_state(app, "Charts are unavailable. Check the reports/ output directory.");
        }
        g_free(image);
        g_free(mlfq_image);
    }
    gtk_widget_set_sensitive(app->tuning_button, TRUE);
    g_free(stdout_text);
    g_free(stderr_text);
}

static void run_tuning_clicked(GtkButton *button, gpointer user_data) {
    AppState *app = user_data;
    gchar *reportgen = g_build_filename(app->app_dir, "reportgen", NULL);
    gchar *out_dir = g_build_filename(app->app_dir, "reports", NULL);
    const gchar *args[] = {reportgen, "--out-dir", out_dir, NULL};
    GError *error = NULL;
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_cwd(launcher, app->app_dir);
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, args, &error);
    g_object_unref(launcher);
    if (!process) {
        set_tuning_status(app, error->message, TRUE);
        g_error_free(error);
        set_tuning_empty_state(app, "Charts will appear here after a successful study run.");
    } else {
        gtk_widget_set_sensitive(app->tuning_button, FALSE);
        set_tuning_status(app, "Running RR and MLFQ studies...", FALSE);
        set_tuning_empty_state(app, "Calculating the RR and MLFQ comparisons...");
        g_subprocess_communicate_utf8_async(process, NULL, NULL, tuning_finished, app);
        g_object_unref(process);
    }
    g_free(reportgen);
    g_free(out_dir);
    (void)button;
}

static GtkWidget *make_scroll(GtkWidget *child) {
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), child);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_widget_set_hexpand(scroll, TRUE);
    return scroll;
}

static GtkWidget *make_text_view(bool editable, bool monospace) {
    GtkWidget *view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), editable);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), editable);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), monospace);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_NONE);
    gtk_widget_set_margin_start(view, 8);
    gtk_widget_set_margin_end(view, 8);
    gtk_widget_set_margin_top(view, 8);
    gtk_widget_set_margin_bottom(view, 8);
    return view;
}

static GtkWidget *make_page_heading(const char *title, const char *subtitle) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(box, "page-heading");
    GtkWidget *heading = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "title-2");
    GtkWidget *description = gtk_label_new(subtitle);
    gtk_label_set_xalign(GTK_LABEL(description), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(description), TRUE);
    gtk_widget_add_css_class(description, "dim-label");
    gtk_box_append(GTK_BOX(box), heading);
    gtk_box_append(GTK_BOX(box), description);
    gtk_widget_set_margin_start(box, 16);
    gtk_widget_set_margin_end(box, 16);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 10);
    return box;
}

static GtkWidget *make_page_root(void) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(page, 12);
    gtk_widget_set_margin_end(page, 12);
    gtk_widget_set_margin_top(page, 8);
    gtk_widget_set_margin_bottom(page, 8);
    return page;
}

static void add_stack_page(GtkStack *stack, GtkWidget *child, const char *name,
                           const char *title, const char *icon_name) {
    gtk_stack_add_titled(stack, child, name, title);
    GtkStackPage *page = gtk_stack_get_page(stack, child);
    gtk_stack_page_set_icon_name(page, icon_name);
}

static void append_labeled_spin(GtkGrid *grid, int row, const char *label, const char *help,
                                double min, double max, double step, double value,
                                GtkWidget **out_spin) {
    GtkWidget *name = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(name), 0.0f);
    gtk_widget_set_tooltip_text(name, help);
    GtkWidget *spin = gtk_spin_button_new_with_range(min, max, step);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), value);
    gtk_widget_set_tooltip_text(spin, help);
    gtk_grid_attach(grid, name, 0, row, 1, 1);
    gtk_grid_attach(grid, spin, 1, row, 1, 1);
    *out_spin = spin;
}

static void add_export_button(GtkBox *box, const char *label, FileAction action, AppState *app) {
    GtkWidget *button = gtk_button_new_with_label(label);
    g_object_set_data(G_OBJECT(button), "action", GINT_TO_POINTER((int)action));
    g_signal_connect(button, "clicked", G_CALLBACK(export_clicked), app);
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    gtk_box_append(box, button);
}

static GtkWidget *build_workload_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Workload",
        "Edit process records in the table. CPU and I/O bursts alternate; errors are marked on the affected row."));
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    const struct { const char *label; GCallback callback; } actions[] = {
        {"Add row", G_CALLBACK(workload_add_row)},
        {"Validate", G_CALLBACK(validate_clicked)},
        {"Open...", G_CALLBACK(open_workload_clicked)},
        {"Save", G_CALLBACK(save_workload_clicked)}
    };
    for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); i++) {
        GtkWidget *button = gtk_button_new_with_label(actions[i].label);
        g_signal_connect(button, "clicked", actions[i].callback, app);
        gtk_box_append(GTK_BOX(toolbar), button);
    }
    add_surface_style(toolbar);
    gtk_widget_set_margin_start(toolbar, 16);
    gtk_widget_set_margin_end(toolbar, 16);
    gtk_box_append(GTK_BOX(page), toolbar);
    GtkWidget *generator_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    const gchar *generator_types[] = {
        "CPU-bound", "I/O-bound", "Mixed", "Starvation", "Hand-check", NULL
    };
    GtkStringList *type_names = gtk_string_list_new(generator_types);
    app->generator_type = gtk_drop_down_new(G_LIST_MODEL(type_names), NULL);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(app->generator_type), 2);
    app->generator_seed = gtk_spin_button_new_with_range(0, 4294967295.0, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->generator_seed), 3003);
    app->generator_count = gtk_spin_button_new_with_range(1, 1000, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->generator_count), 12);
    GtkWidget *generate = gtk_button_new_with_label("Generate");
    g_signal_connect(generate, "clicked", G_CALLBACK(generate_workload_clicked), app);
    gtk_widget_set_tooltip_text(generate, "Generate a deterministic workload from the selected type, seed, and count.");
    gtk_box_append(GTK_BOX(generator_bar), gtk_label_new("Type"));
    gtk_box_append(GTK_BOX(generator_bar), app->generator_type);
    gtk_box_append(GTK_BOX(generator_bar), gtk_label_new("Seed"));
    gtk_box_append(GTK_BOX(generator_bar), app->generator_seed);
    gtk_box_append(GTK_BOX(generator_bar), gtk_label_new("Count"));
    gtk_box_append(GTK_BOX(generator_bar), app->generator_count);
    gtk_box_append(GTK_BOX(generator_bar), generate);
    add_surface_style(generator_bar);
    gtk_widget_set_margin_start(generator_bar, 16);
    gtk_widget_set_margin_end(generator_bar, 16);
    gtk_box_append(GTK_BOX(page), generator_bar);
    app->workload_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(app->workload_grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(app->workload_grid), 5);
    add_surface_style(app->workload_grid);
    gtk_widget_set_margin_start(app->workload_grid, 16);
    gtk_widget_set_margin_end(app->workload_grid, 16);
    gtk_box_append(GTK_BOX(page), make_scroll(app->workload_grid));
    return page;
}

static GtkWidget *build_setup_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Setup",
        "Choose algorithms and settings. Each selected algorithm runs from the same validated workload."));
    GtkWidget *algorithm_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *algorithm_title = gtk_label_new("Algorithms");
    gtk_label_set_xalign(GTK_LABEL(algorithm_title), 0.0f);
    gtk_widget_add_css_class(algorithm_title, "heading");
    gtk_box_append(GTK_BOX(algorithm_box), algorithm_title);
    static const char *const algorithm_help[ALG_COUNT] = {
        "Arrival order; one burst runs to completion.",
        "Shortest predicted burst; non-preemptive.",
        "Shortest actual burst (oracle).",
        "Predicted remaining time; preemptive.",
        "Actual remaining time; preemptive oracle.",
        "Lower number wins; aging can help.",
        "Preemptive priority; aging can help.",
        "Rotate ready jobs at each quantum.",
        "Multilevel queues; demotion and boosts."
    };
    for (int i = 0; i < ALG_COUNT; i++) {
        GtkWidget *check = gtk_check_button_new_with_label(alg_id_name((AlgId)i));
        gtk_check_button_set_active(GTK_CHECK_BUTTON(check), TRUE);
        gtk_widget_set_tooltip_text(check, algorithm_help[i]);
        app->algorithm_checks[i] = check;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *description = gtk_label_new(algorithm_help[i]);
        gtk_label_set_xalign(GTK_LABEL(description), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(description), FALSE);
        gtk_label_set_ellipsize(GTK_LABEL(description), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(description), 38);
        gtk_widget_set_hexpand(description, TRUE);
        gtk_widget_add_css_class(description, "dim-label");
        gtk_box_append(GTK_BOX(row), check);
        gtk_box_append(GTK_BOX(row), description);
        gtk_box_append(GTK_BOX(algorithm_box), row);
    }

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 14);
    append_labeled_spin(GTK_GRID(grid), 0, "Context switch cost", "Ticks charged for a switch between different processes.", 0, 1000, 1, DEFAULT_CS, &app->cs_spin);
    append_labeled_spin(GTK_GRID(grid), 1, "Prediction alpha", "EWMA weight for the most recent completed CPU burst.", 0, 1, 0.05, DEFAULT_ALPHA, &app->alpha_spin);
    append_labeled_spin(GTK_GRID(grid), 2, "Initial tau", "Initial predicted CPU burst length for SJF/SRTF.", 0.1, 1000000, 0.5, DEFAULT_TAU0, &app->tau0_spin);
    append_labeled_spin(GTK_GRID(grid), 3, "Aging interval", "Ready-queue ticks per priority improvement; 0 disables aging.", 0, 100000, 1, DEFAULT_AGING_INTERVAL, &app->aging_spin);
    append_labeled_spin(GTK_GRID(grid), 4, "RR quantum", "Round Robin time slice in useful CPU ticks.", 1, 100000, 1, DEFAULT_RR_QUANTUM, &app->quantum_spin);
    append_labeled_spin(GTK_GRID(grid), 5, "MLFQ boost", "Periodic boost interval; 0 disables priority boosts.", 0, 1000000, 1, DEFAULT_MLFQ_BOOST, &app->mlfq_boost_spin);
    GtkWidget *quanta_label = gtk_label_new("MLFQ quanta");
    gtk_label_set_xalign(GTK_LABEL(quanta_label), 0.0f);
    gtk_widget_set_tooltip_text(quanta_label, "Comma-separated per-level CPU allotments; last queue must be 0 (FCFS), e.g. 4,8,0.");
    app->mlfq_quanta_entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(app->mlfq_quanta_entry), "4,8,0");
    gtk_grid_attach(GTK_GRID(grid), quanta_label, 0, 6, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->mlfq_quanta_entry, 1, 6, 1, 1);

    GtkWidget *run = gtk_button_new_with_label("Run simulation");
    gtk_widget_add_css_class(run, "suggested-action");
    g_signal_connect(run, "clicked", G_CALLBACK(run_simulation), app);
    app->run_button = run;
    gtk_widget_set_halign(run, GTK_ALIGN_START);
    gtk_widget_set_margin_top(run, 14);

    GtkWidget *settings = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    add_surface_style(settings);
    gtk_box_append(GTK_BOX(settings), algorithm_box);
    gtk_box_append(GTK_BOX(settings), grid);
    gtk_box_append(GTK_BOX(settings), run);
    gtk_widget_set_margin_start(settings, 18);
    gtk_widget_set_margin_end(settings, 18);
    gtk_widget_set_margin_bottom(settings, 18);
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(paned), settings);
    GtkWidget *guide = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    add_surface_style(guide);
    GtkWidget *guide_title = gtk_label_new("How the settings affect a run");
    gtk_label_set_xalign(GTK_LABEL(guide_title), 0.0f);
    gtk_widget_add_css_class(guide_title, "heading");
    gtk_box_append(GTK_BOX(guide), guide_title);
    static const char *const setting_notes[] = {
        "Context switches add overhead when the CPU changes processes; the first dispatch is free.",
        "Predicted SJF/SRTF update tau with exponential averaging. Oracle variants use actual burst lengths.",
        "Priority aging improves a waiting process by one level every configured interval, down to zero.",
        "Round Robin's quantum counts useful CPU time and begins after the context switch.",
        "MLFQ allotment accumulates across I/O; a boost returns ready processes to the top queue."
    };
    for (size_t i = 0; i < G_N_ELEMENTS(setting_notes); i++) {
        GtkWidget *note = gtk_label_new(setting_notes[i]);
        gtk_label_set_xalign(GTK_LABEL(note), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(note), TRUE);
        gtk_widget_add_css_class(note, "dim-label");
        gtk_box_append(GTK_BOX(guide), note);
    }
    gtk_paned_set_end_child(GTK_PANED(paned), guide);
    gtk_paned_set_position(GTK_PANED(paned), 550);
    gtk_box_append(GTK_BOX(page), make_scroll(paned));
    return page;
}

static GtkWidget *build_timeline_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Timeline",
        "All algorithms share one time axis. CPU blocks identify PIDs; hatched blocks are context switches and outlined blocks are idle time."));
    GtkWidget *controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    const struct { const char *label; GCallback callback; } playback[] = {
        {"Play", G_CALLBACK(playback_play)},
        {"Pause", G_CALLBACK(playback_pause)},
        {"Step", G_CALLBACK(playback_step)}
    };
    for (size_t i = 0; i < sizeof(playback) / sizeof(playback[0]); i++) {
        GtkWidget *button = gtk_button_new_with_label(playback[i].label);
        g_signal_connect(button, "clicked", playback[i].callback, app);
        gtk_box_append(GTK_BOX(controls), button);
    }
    GtkWidget *speed_label = gtk_label_new("Speed (ms/tick)");
    app->timeline_speed = gtk_spin_button_new_with_range(20, 2000, 20);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->timeline_speed), 250);
    GtkWidget *scale_label = gtk_label_new("Zoom (px/tick)");
    app->timeline_scale = gtk_spin_button_new_with_range(2, 80, 2);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->timeline_scale), 16);
    g_signal_connect(app->timeline_scale, "value-changed", G_CALLBACK(on_scale_changed), app);
    gtk_box_append(GTK_BOX(controls), speed_label);
    gtk_box_append(GTK_BOX(controls), app->timeline_speed);
    gtk_box_append(GTK_BOX(controls), scale_label);
    gtk_box_append(GTK_BOX(controls), app->timeline_scale);
    app->timeline_algorithm = gtk_drop_down_new(NULL, NULL);
    gtk_widget_set_tooltip_text(app->timeline_algorithm,
                                "Select which algorithm's ready and I/O sets to inspect.");
    g_signal_connect(app->timeline_algorithm, "notify::selected",
                     G_CALLBACK(on_timeline_algorithm_changed), app);
    gtk_box_append(GTK_BOX(controls), gtk_label_new("State view"));
    gtk_box_append(GTK_BOX(controls), app->timeline_algorithm);
    GtkWidget *fit = gtk_button_new_with_label("Fit");
    g_signal_connect(fit, "clicked", G_CALLBACK(fit_timeline_clicked), app);
    gtk_box_append(GTK_BOX(controls), fit);
    add_surface_style(controls);
    gtk_widget_set_margin_start(controls, 16);
    gtk_widget_set_margin_end(controls, 16);
    gtk_box_append(GTK_BOX(page), controls);
    app->timeline_state = gtk_label_new("Run a simulation to inspect process states.");
    gtk_label_set_xalign(GTK_LABEL(app->timeline_state), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(app->timeline_state), TRUE);
    gtk_widget_add_css_class(app->timeline_state, "monospace");
    gtk_widget_add_css_class(app->timeline_state, "status-strip");
    gtk_widget_set_margin_start(app->timeline_state, 16);
    gtk_widget_set_margin_end(app->timeline_state, 16);
    gtk_box_append(GTK_BOX(page), app->timeline_state);
    app->timeline_area = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(app->timeline_area), draw_timeline, app, NULL);
    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(timeline_hover), app);
    gtk_widget_add_controller(app->timeline_area, motion);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(app->timeline_area), 1000);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(app->timeline_area), 240);
    gtk_box_append(GTK_BOX(page), make_scroll(app->timeline_area));
    return page;
}

static GtkWidget *build_process_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Processes",
        "Per-process turnaround, waiting, response, context-switch entries, state transitions, and predicted versus actual CPU bursts."));
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    add_surface_style(content);
    app->process_area = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(app->process_area),
                                   draw_process_states, app, NULL);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(app->process_area), 1000);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(app->process_area), 220);
    gtk_box_append(GTK_BOX(content), app->process_area);
    GtkWidget *view = make_text_view(false, true);
    app->process_view = GTK_TEXT_VIEW(view);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(app->process_view),
                             "Run a simulation to view process metrics, state transitions, and burst predictions.",
                             -1);
    gtk_widget_set_size_request(view, -1, 300);
    gtk_box_append(GTK_BOX(content), view);
    gtk_box_append(GTK_BOX(page), make_scroll(content));
    return page;
}

static GtkWidget *build_compare_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Compare",
        "Click any metric heading to sort. An asterisk marks the best value in each column."));
    GtkWidget *grid = gtk_grid_new();
    add_surface_style(grid);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_widget_set_margin_start(grid, 16);
    gtk_widget_set_margin_end(grid, 16);
    app->compare_grid = grid;
    rebuild_compare_table(app);
    gtk_box_append(GTK_BOX(page), make_scroll(grid));
    app->comparison_area = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(app->comparison_area), draw_comparison, app, NULL);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(app->comparison_area), 900);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(app->comparison_area), 340);
    add_surface_style(app->comparison_area);
    gtk_widget_set_vexpand(app->comparison_area, FALSE);
    gtk_box_append(GTK_BOX(page), app->comparison_area);
    return page;
}

static GtkWidget *build_tuning_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Tuning",
        "Run the registered RR quantum sweep (1-20) and MLFQ queue-count comparison on all standard workloads. The written selection rule is applied unchanged."));
    GtkWidget *button = gtk_button_new_with_label("Run RR and MLFQ studies");
    gtk_widget_add_css_class(button, "suggested-action");
    g_signal_connect(button, "clicked", G_CALLBACK(run_tuning_clicked), app);
    app->tuning_button = button;
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    gtk_widget_set_margin_start(button, 16);
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(actions), button);
    app->tuning_status = gtk_label_new("No tuning results yet.");
    gtk_label_set_xalign(GTK_LABEL(app->tuning_status), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(app->tuning_status), TRUE);
    gtk_widget_set_margin_start(app->tuning_status, 16);
    gtk_box_append(GTK_BOX(actions), app->tuning_status);
    add_surface_style(actions);
    gtk_box_append(GTK_BOX(page), actions);
    app->tuning_picture = gtk_picture_new();
    app->tuning_mlfq_picture = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(app->tuning_picture), TRUE);
    gtk_picture_set_can_shrink(GTK_PICTURE(app->tuning_mlfq_picture), TRUE);
    app->tuning_empty_state = gtk_label_new(
        "Run the study to generate Round Robin and MLFQ tuning charts.");
    gtk_label_set_wrap(GTK_LABEL(app->tuning_empty_state), TRUE);
    gtk_widget_add_css_class(app->tuning_empty_state, "dim-label");
    gtk_widget_set_size_request(app->tuning_empty_state, -1, 180);
    gtk_widget_set_valign(app->tuning_empty_state, GTK_ALIGN_CENTER);
    GtkWidget *charts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    add_surface_style(charts);
    gtk_box_append(GTK_BOX(charts), app->tuning_empty_state);
    gtk_box_append(GTK_BOX(charts), app->tuning_picture);
    gtk_box_append(GTK_BOX(charts), app->tuning_mlfq_picture);
    gtk_widget_set_visible(app->tuning_picture, FALSE);
    gtk_widget_set_visible(app->tuning_mlfq_picture, FALSE);
    gtk_box_append(GTK_BOX(page), make_scroll(charts));
    return page;
}

static GtkWidget *build_export_page(AppState *app) {
    GtkWidget *page = make_page_root();
    gtk_box_append(GTK_BOX(page), make_page_heading("Export",
        "Save raw simulator JSON, summary and per-process CSV tables, or PNG charts drawn by the shared Cairo renderer."));
    GtkWidget *exports = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    add_surface_style(exports);
    add_export_button(GTK_BOX(exports), "Raw JSON...", FILE_EXPORT_JSON, app);
    add_export_button(GTK_BOX(exports), "Algorithm summary CSV...", FILE_EXPORT_SUMMARY, app);
    add_export_button(GTK_BOX(exports), "Per-process CSV...", FILE_EXPORT_PROCESSES, app);
    add_export_button(GTK_BOX(exports), "Gantt PNG...", FILE_EXPORT_GANTT, app);
    add_export_button(GTK_BOX(exports), "Comparison PNG...", FILE_EXPORT_COMPARE, app);
    gtk_widget_set_margin_start(exports, 18);
    gtk_box_append(GTK_BOX(page), exports);
    return page;
}

static gchar *find_app_directory(void) {
    GError *error = NULL;
    gchar *exe = g_file_read_link("/proc/self/exe", &error);
    if (!exe) {
        g_clear_error(&error);
        return g_get_current_dir();
    }
    gchar *directory = g_path_get_dirname(exe);
    g_free(exe);
    return directory;
}

static void on_activate(GtkApplication *application, gpointer user_data) {
    AppState *app = user_data;
    if (app->window) {
        gtk_window_present(GTK_WINDOW(app->window));
        return;
    }
    app->application = application;
    app->app_dir = find_app_directory();
    install_app_styles();
    adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
                                       ADW_COLOR_SCHEME_DEFAULT);
    app->window = adw_application_window_new(GTK_APPLICATION(application));
    gtk_window_set_title(GTK_WINDOW(app->window), "CPU Scheduling Simulator");
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1366, 768);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *header = adw_header_bar_new();
    GtkWidget *sample = gtk_button_new_with_label("Load sample");
    g_signal_connect(sample, "clicked", G_CALLBACK(open_sample_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), sample);
    GtkWidget *open = gtk_button_new_with_label("Open...");
    g_signal_connect(open, "clicked", G_CALLBACK(open_workload_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), open);
    GtkWidget *save = gtk_button_new_with_label("Save");
    g_signal_connect(save, "clicked", G_CALLBACK(save_workload_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), save);
    gtk_box_append(GTK_BOX(root), header);

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    app->stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(app->stack), GTK_STACK_TRANSITION_TYPE_NONE);
    gtk_widget_set_vexpand(app->stack, TRUE);
    GtkWidget *sidebar = gtk_stack_sidebar_new();
    gtk_widget_add_css_class(sidebar, "navigation-sidebar");
    gtk_stack_sidebar_set_stack(GTK_STACK_SIDEBAR(sidebar), GTK_STACK(app->stack));
    gtk_widget_set_size_request(sidebar, 170, -1);
    gtk_box_append(GTK_BOX(content), sidebar);
    GtkWidget *divider = gtk_separator_new(GTK_ORIENTATION_VERTICAL);
    gtk_box_append(GTK_BOX(content), divider);
    gtk_widget_set_hexpand(app->stack, TRUE);
    gtk_box_append(GTK_BOX(content), app->stack);

    add_stack_page(GTK_STACK(app->stack), build_workload_page(app), "workload",
                   "Workload", "document-edit-symbolic");
    add_stack_page(GTK_STACK(app->stack), build_setup_page(app), "setup",
                   "Setup", "preferences-system-symbolic");
    add_stack_page(GTK_STACK(app->stack), build_timeline_page(app), "timeline",
                   "Timeline", "view-list-symbolic");
    add_stack_page(GTK_STACK(app->stack), build_process_page(app), "processes",
                   "Processes", "system-users-symbolic");
    add_stack_page(GTK_STACK(app->stack), build_compare_page(app), "compare",
                   "Compare", "view-grid-symbolic");
    add_stack_page(GTK_STACK(app->stack), build_tuning_page(app), "tuning",
                   "Tuning", "preferences-other-symbolic");
    add_stack_page(GTK_STACK(app->stack), build_export_page(app), "export",
                   "Export", "document-save-symbolic");
    gtk_box_append(GTK_BOX(root), content);

    app->status = gtk_label_new("Load a sample workload, edit it, then choose Setup > Run simulation.");
    gtk_label_set_xalign(GTK_LABEL(app->status), 0.0f);
    gtk_widget_set_hexpand(app->status, TRUE);
    GtkWidget *status_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(status_row, 12);
    gtk_widget_set_margin_end(status_row, 12);
    gtk_widget_set_margin_top(status_row, 6);
    gtk_widget_set_margin_bottom(status_row, 6);
    gtk_widget_add_css_class(status_row, "status-strip");
    gtk_box_append(GTK_BOX(status_row), app->status);
    GtkWidget *run = gtk_button_new_with_label("Run simulation");
    gtk_widget_add_css_class(run, "suggested-action");
    gtk_widget_set_tooltip_text(run, "Run the selected scheduling algorithms on this workload.");
    g_signal_connect(run, "clicked", G_CALLBACK(run_simulation), app);
    app->global_run_button = run;
    gtk_box_append(GTK_BOX(status_row), run);
    gtk_box_append(GTK_BOX(root), status_row);

    adw_application_window_set_content(ADW_APPLICATION_WINDOW(app->window), root);
    gchar *sample_path = g_build_filename(app->app_dir, "workloads", "hand_calc.txt", NULL);
    load_workload_path(app, sample_path);
    g_free(sample_path);
    gtk_window_present(GTK_WINDOW(app->window));
    if (app->smoke_test) {
        g_idle_add(smoke_run_simulation, app);
    }
}

int main(int argc, char **argv) {
    AppState app = {0};
    app.sort_by = 2;
    app.sort_descending = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--smoke-test") == 0) {
            app.smoke_test = true;
            for (int j = i; j < argc; j++) argv[j] = argv[j + 1];
            argc--;
            i--;
        }
    }
    app.workload_rows = g_ptr_array_new_with_free_func(workload_row_free);
    GtkApplication *application = GTK_APPLICATION(
        adw_application_new("org.schedsim.CPUSimulator", SCHEDSIM_APPLICATION_FLAGS));
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), &app);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    stop_playback(&app);
    workload_free(&app.workload);
    free_gui_batch(&app.batch);
    g_ptr_array_free(app.workload_rows, TRUE);
    g_free(app.app_dir);
    g_free(app.workload_path);
    g_free(app.raw_json);
    g_free(app.temporary_workload);
    g_free(app.generator_snapshot);
    g_object_unref(application);
    return app.smoke_failed ? 1 : status;
}
