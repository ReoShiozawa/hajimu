#ifndef HAJIMU_DEV_CLI_H
#define HAJIMU_DEV_CLI_H

/* 開発用コマンド以外は -1 を返し、通常のスクリプト実行に戻す。 */
int dev_command(int argc, char **argv);

#endif
