#ifndef DSFL_PROJECT_H
#define DSFL_PROJECT_H

#include "engine.h"

typedef enum { PRJ_OK = 0, PRJ_LOADED_BACKUP, PRJ_ERR_OPEN, PRJ_ERR_WRITE, PRJ_ERR_CORRUPT, PRJ_ERR_VERSION, PRJ_ERR_NOMEM } ProjectResult;

#define PROJECT_MAX_SIZE (160 * 1024)

ProjectResult project_save(const Project *p, const char *path);
ProjectResult project_load(Project *p, const char *path);
const char *project_error_str(ProjectResult r);

uint32_t project_crc32(const uint8_t *d, uint32_t n);
uint32_t project_serialize(const Project *p, uint8_t *buf, uint32_t cap);
ProjectResult project_deserialize(Project *p, const uint8_t *buf, uint32_t n);

extern Project project_scratch;

#endif
