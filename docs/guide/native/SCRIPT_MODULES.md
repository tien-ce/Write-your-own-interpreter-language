# Script Modules: the Module Loader

> **Audience:** host developers who let scripts `import` other `.ti` files (`import ../lib/calibration;`). Script side: [LANGUAGE.md](../script/LANGUAGE.md), section 14. Modules written in C: [MODULES.md](MODULES.md).

The library never touches a filesystem and gives a module name no meaning: the host registers one **module loader** callback that turns a name into source text and a path. Without a loader, `import` finds only native modules.

**Reference code:** `cli_module_loader` in `cli/main.c`; tests: `tests/test_script_module.c`; example project: `examples/ti/project_1/`.

---

## 1. API (`src/TienInterpreter.h`)

```c
typedef ti_status_t (*ti_module_loader_t)(const char *importer_path, const char *name,
                                          char **text_out, char **path_out);
void        ti_register_module_loader(ti_module_loader_t loader);   /* NULL: no script modules */

/* The main script's path is given where its source is compiled (may be NULL) */
ti_program_t *ti_compile(const char *source_code, const char *path);     /* then ti_create + ti_execute */
ti_status_t   ti_run_string(const char *source_code, const char *path);
ti_status_t   ti_run_string_take(char *source_code, const char *path);
```

| Parameter | Meaning |
| :--- | :--- |
| `importer_path` | Path of the **file that has the `import`**: for the main script the `path` given to `ti_compile` / `ti_run_string` / `ti_run_string_take`, for a module the path this loader returned for it. `NULL` when the host gave none. Taken from the running namespace (`rt->ns->prog->path`). |
| `name` | Module name exactly as written after `import`: `"config"`, `"sensors/temperature"`, `"../lib/calibration"`, `"./util/counter"`. Its syntax is fixed by the parser (`('./' \| '../')* ID ('/' ID)*`), its meaning is the loader's. |
| `text_out` | Receives the source text, NUL-terminated, allocated with `ti_raw_malloc`. |
| `path_out` | Receives the path of the module's file, allocated with `ti_raw_malloc`. **Required:** it is the module's identity (section 2), and it becomes `importer_path` for the imports written inside that module. |

| Loader returns | Script sees |
| :--- | :--- |
| `TI_OK` with both buffers set | The module is compiled (once) and imported. |
| `TI_ERR_UNDEFINED` | `Unknown module 'x'` |
| Any other status (`TI_ERR_NO_MEMORY`, ...) | `Cannot load module 'x': <reason>` |
| `TI_OK` with a `NULL` buffer | `Cannot load module 'x': the loader returned no source` (or `no path`) |

**Ownership:** on `TI_OK` the library owns both buffers and frees them with `ti_raw_free` (after compiling, or at once when the module is already loaded). On any other status the library reads neither out parameter: free what you allocated and leave them alone.

All three compile functions copy `path`. `ti_run_string_take` also takes the main script's source like a loader buffer (`ti_raw_malloc`, freed by the library); `ti_compile` and `ti_run_string` only read the source. The path belongs to the program, not the runtime: `ti_create` and `ti_execute` take none.

A runtime error names the file whose code raised it (the module's path, or only the line when the script has no path).

---

## 2. The Path Is the Module's Identity

The runtime keeps one instance per module file. On every import of a name that no native module has:
1. The loader is called and returns text and path.
2. If a module was already loaded from that path (`strcmp` with each module's `ns->prog->path`), it is reused (its top level does not run again) and the text is freed unread.
3. Otherwise the text is compiled, the module gets its own namespace, and its top level runs once.

So:
* **Return one spelling per file.** `project/sensors/cal.ti` and `project/lib/../sensors/cal.ti` are two modules to the library. A host with a real filesystem should return a canonical path (`realpath` on POSIX).
* Then any two names that lead to one file are one module (`==` is true, one set of variables), whatever the host's naming scheme.
* The loader runs (and reads the file) **every time an `import` statement runs**, also when the module is already loaded.

---

## 3. Example: Names Relative to the Importing File (the CLI)

The CLI reads a module name as a path relative to the file that has the `import`, plus `.ti`: in `project/sensors/temperature.ti`, `import calibration;` is `project/sensors/calibration.ti` and `import ../lib/math;` is `project/lib/math.ti`. It returns `realpath`, so main's `import sensors/calibration;` and temperature's `import calibration;` are one module.

```c
static ti_status_t cli_module_loader(const char *importer_path, const char *name, char **text_out, char **path_out)
{
    /* Step 1: the directory part of the importer's path, '/' included ("" when there is none) */
    size_t dir_len = 0;
    const char *slash = (importer_path != NULL) ? strrchr(importer_path, '/') : NULL;
    if (slash != NULL) {
        dir_len = (size_t)(slash - importer_path) + 1;
    }

    /* Step 2: "<dir><name>.ti" as written, e.g. "project/sensors/../lib/math.ti" */
    size_t name_len = strlen(name);
    char *joined = malloc(dir_len + name_len + sizeof(".ti"));
    if (joined == NULL) {
        return TI_ERR_NO_MEMORY;
    }
    if (dir_len > 0) {
        memcpy(joined, importer_path, dir_len);
    }
    memcpy(joined + dir_len, name, name_len);
    memcpy(joined + dir_len + name_len, ".ti", sizeof(".ti"));

    /* Step 3: one spelling per file (fails with ENOENT when the file does not exist) */
    char *canonical = realpath(joined, NULL);
    int error = errno;
    free(joined);
    if (canonical == NULL) {
        return (error == ENOENT || error == ENOTDIR) ? TI_ERR_UNDEFINED : TI_ERR_RUNTIME;
    }

    /* Step 4: the library frees the path with ti_raw_free: copy it into a ti_raw_malloc buffer */
    char *path = ti_raw_malloc(strlen(canonical) + 1);
    if (path == NULL) {
        free(canonical);
        return TI_ERR_NO_MEMORY;
    }
    strcpy(path, canonical);
    free(canonical);

    /* Step 5: read the file into a ti_raw_malloc buffer; on failure hand nothing over */
    char *text = read_string_from_file(path);
    if (text == NULL) {
        error = errno;
        ti_raw_free(path);
        return (error == ENOENT) ? TI_ERR_UNDEFINED : (error == ENOMEM) ? TI_ERR_NO_MEMORY : TI_ERR_RUNTIME;
    }

    *text_out = text;
    *path_out = path;
    return TI_OK;
}

int main(int argc, char *argv[])
{
    ti_register_module_loader(cli_module_loader);
    ti_run_string_take(read_string_from_file(argv[1]), argv[1]);   /* argv[1]: importer_path of main's imports */
}
```

---

## 4. Other Naming Schemes

The loader decides what a name means; the library only needs one path per file back:

| Host | Loader |
| :--- | :--- |
| Names from one fixed root (an ESP32 with modules on SPIFFS, no working directory) | Ignore `importer_path`; build `"/spiffs/" + name + ".ti"`. The path is absolute, so it is the same for every import of that file. |
| Names from the main script's directory (a project root) | Remember the path you passed to `ti_compile` / `ti_run_string*` and resolve from its directory; ignore `importer_path`. |
| A search list (like Python's `sys.path`) | Try each directory in order; return the first file found. |
| Modules that are not files (built into flash, fetched over a link) | Return any unique string as the path, for example `"flash:sensors/temperature"`. It is shown in error messages. |

---

## 5. Rules

* Register the loader at startup, before any runtime is created: it is not locked.
* The loader runs on the script's thread while the script holds its runtime's execution lock. Keep it short, and do not call TI API functions from it.
* Allocate both returned buffers with `ti_raw_malloc` (never `malloc`, a literal or a flash string).
