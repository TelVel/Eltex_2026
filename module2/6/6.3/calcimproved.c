#include <dirent.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PLUGINS 64

typedef float (*calc_fn)(float, float);

typedef struct {
    char file[256];
    char title[128];
    void *handle;
    calc_fn fn;
} Plugin;

static int cmp_plugin(const void *a, const void *b) {
    return strcmp(((const Plugin *)a)->file, ((const Plugin *)b)->file);
}

static void copy_text(char *dst, size_t dst_size, const char *src) {
    size_t i = 0;
    if (dst_size == 0) return;
    while (src[i] != '\0' && i + 1 < dst_size) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int ends_with(const char *name, const char *suffix) {
    size_t name_len = strlen(name);
    size_t suffix_len = strlen(suffix);
    return name_len >= suffix_len && strcmp(name + name_len - suffix_len, suffix) == 0;
}

static void unload_plugins(Plugin *plugins, int count) {
    for (int i = 0; i < count; i++)
        dlclose(plugins[i].handle);
}

static int load_plugins(Plugin *plugins) {
    DIR *dir = opendir("lib");
    struct dirent *ent;
    int count = 0;

    if (dir == NULL) {
        printf("No lib/ directory\n");
        return 0;
    }

    while ((ent = readdir(dir)) != NULL && count < MAX_PLUGINS) {
        char path[512];
        void *handle;
        calc_fn fn;
        const char *title;
        const char *err;
        int written;

        if (!ends_with(ent->d_name, ".so")) continue;
        written = snprintf(path, sizeof path, "lib/%s", ent->d_name);
        if (written < 0 || (size_t)written >= sizeof path) continue;

        handle = dlopen(path, RTLD_LAZY);
        if (handle == NULL) {
            fprintf(stderr, "%s: %s\n", path, dlerror());
            continue;
        }

        dlerror();
        fn = dlsym(handle, "plugin_calc");
        err = dlerror();
        if (err != NULL || fn == NULL) {
            fprintf(stderr, "%s: no plugin_calc\n", path);
            dlclose(handle);
            continue;
        }

        title = ent->d_name;
        dlerror();
        {
            const char *exported = dlsym(handle, "plugin_name");
            if (dlerror() == NULL && exported != NULL && exported[0] != '\0')
                title = exported;
        }

        copy_text(plugins[count].file, sizeof plugins[count].file, ent->d_name);
        copy_text(plugins[count].title, sizeof plugins[count].title, title);
        plugins[count].handle = handle;
        plugins[count].fn = fn;
        count++;
    }
    closedir(dir);
    qsort(plugins, (size_t)count, sizeof(Plugin), cmp_plugin);
    return count;
}

int main(void) {
    int cmd = 1;

    while (cmd) {
        Plugin plugins[MAX_PLUGINS];
        int count = load_plugins(plugins);
        float a, b, result;

        printf("Menu\n");
        for (int i = 0; i < count; i++)
            printf("%d. %s\n", i + 1, plugins[i].title);
        printf("0. Exit\n");
        printf("Enter Option: ");
        if (scanf("%d", &cmd) != 1) {
            unload_plugins(plugins, count);
            break;
        }
        fseek(stdin, 0, SEEK_END);
        if (cmd == 0) {
            unload_plugins(plugins, count);
            break;
        }
        if (cmd < 1 || cmd > count) {
            printf("Unknown option\n");
            unload_plugins(plugins, count);
            continue;
        }
        printf("Enter your numbers: ");
        if (scanf("%f %f", &a, &b) != 2) {
            unload_plugins(plugins, count);
            break;
        }
        result = plugins[cmd - 1].fn(a, b);
        if (result != INFINITY) printf("Result: %f\n ", result);
        else printf("Can't divide by zero\n");
        unload_plugins(plugins, count);
    }
    return 0;
}
