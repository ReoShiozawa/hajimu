#ifndef HAJIMU_APP_BUNDLE_H
#define HAJIMU_APP_BUNDLE_H

int app_enter_directory(void);
int app_build(const char *source, const char *dest, int count, char **resources);

#endif
