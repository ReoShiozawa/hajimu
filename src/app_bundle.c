#include "app_bundle.h"
#include "bytecode.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define HOST "hajimu-app-host.exe"
#define ENTRY "app.exe"
#define NEW_DIR(path) _mkdir(path)
#define CHANGE_DIR(path) _chdir(path)
#else
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#define HOST "hajimu-app-host"
#define ENTRY "app"
#define NEW_DIR(path) mkdir(path,0755)
#define CHANGE_DIR(path) chdir(path)
#endif

enum { PATH_CAP=4096 };

// argv[0] や作業ディレクトリではなく、OSが解決した実体の場所を使う。
static bool executable_dir(char *path) {
#ifdef _WIN32
    wchar_t w[PATH_CAP];
    DWORD n=GetModuleFileNameW(NULL,w,PATH_CAP);
    if (!n || n>=PATH_CAP || !WideCharToMultiByte(CP_UTF8,0,w,-1,path,PATH_CAP,NULL,NULL)) return false;
    for (char *c=path;*c;c++) if (*c=='\\') *c='/';
#elif defined(__APPLE__)
    uint32_t cap=PATH_CAP;
    char raw[PATH_CAP];
    if (_NSGetExecutablePath(raw,&cap) || !realpath(raw,path)) return false;
#elif defined(__linux__)
    ssize_t size=readlink("/proc/self/exe",path,PATH_CAP);
    if (size<=0 || size>=PATH_CAP) return false;
    path[size]=0;
#else
    return false;
#endif
    char *sep=strrchr(path,'/');
    if (!sep) return false;
    sep[1]=0;
    return true;
}

int app_enter_directory(void) {
    char dir[PATH_CAP];
    if (!executable_dir(dir) || CHANGE_DIR(dir)) {
        fprintf(stderr,"アプリの配置先を開けません。\n");
        return 1;
    }
    return 0;
}

static bool join(char *out,const char *dir,const char *file) {
    int n=snprintf(out,PATH_CAP,"%s/%s",dir,file);
    return n>0 && n<PATH_CAP;
}

static bool regular(const char *path) {
#ifdef _WIN32
    struct stat st;
    return !stat(path,&st) && S_ISREG(st.st_mode);
#else
    struct stat st;
    return !lstat(path,&st) && S_ISREG(st.st_mode);
#endif
}

static bool copy_to(const char *src,const char *dir,const char *name) {
    char path[PATH_CAP];
    if (!regular(src) || !join(path,dir,name)) return false;
#ifdef _WIN32
    wchar_t from[PATH_CAP],to[PATH_CAP];
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,src,-1,from,PATH_CAP) &&
           MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,to,PATH_CAP) &&
           CopyFileW(from,to,TRUE);
#else
    char buffer[16384];
    FILE *in=fopen(src,"rb");
    if (!in) return false;
    FILE *out=fopen(path,"wbx");
    if (!out) { fclose(in); return false; }
    size_t n;
    bool ok=true;
    while ((n=fread(buffer,1,sizeof(buffer),in))>0) {
        if (fwrite(buffer,1,n,out)!=n) { ok=false; break; }
    }
    if (ferror(in)) ok=false;
    fclose(in);
    if (fclose(out)) ok=false;
    if (ok && !strcmp(name,ENTRY)) ok=chmod(path,0755)==0;
    if (!ok) remove(path);
    return ok;
#endif
}

#ifdef _WIN32
// 配布工程で列挙したDLLとライセンスだけを含める。PATHからは収集しない。
static bool copy_runtime(const char *dir,const char *dest) {
    char path[PATH_CAP],name[PATH_CAP];
    if (!join(path,dir,"app-runtime.txt")) return false;
    FILE *manifest=fopen(path,"r");
    if (!manifest) return false;
    bool ok=true, copied=false;
    while (fgets(name,sizeof(name),manifest)) {
        name[strcspn(name,"\r\n")]=0;
        if (!name[0] || name[0]=='/' || strstr(name,"..") || strpbrk(name,":\\")) { ok=false; break; }
        for (char *s=name; *s; s++) {
            if (*s!='/') continue;
            *s=0;
            if (!join(path,dest,name) || (NEW_DIR(path) && errno!=EEXIST)) ok=false;
            *s='/';
            if (!ok) break;
        }
        if (!ok || !join(path,dir,name) || !copy_to(path,dest,name)) { ok=false; break; }
        copied=true;
    }
    if (ferror(manifest)) ok=false;
    fclose(manifest);
    return ok && copied;
}
#endif

int app_build(const char *source,const char *dest,int count,char **resources) {
    char dir[PATH_CAP],host[PATH_CAP],program[PATH_CAP];
    if (!executable_dir(dir) || !join(host,dir,HOST) || !regular(host)) {
        fprintf(stderr,"本体と同じディレクトリに %s が必要です。\n",HOST);
        return 1;
    }
    if (!join(program,dest,"main.hjp") || NEW_DIR(dest)) {
        fprintf(stderr,"新規ディレクトリを指定してください（上書き不可）: %s\n",dest);
        return 1;
    }
    HjpbMeta meta={0};
    strcpy(meta.name,"main");
    strcpy(meta.version,"1.0.0");
    if (!hjpb_encode(program,&meta,source,strlen(source))) return 1;
#ifdef _WIN32
    if (!copy_runtime(dir,dest)) {
        fprintf(stderr,"配布物の app-runtime.txt とDLLを確認してください。\n");
        return 1;
    }
#else
    char license[PATH_CAP];
    if ((!join(license,dir,"LICENSE") || !regular(license)) &&
        (!join(license,dir,"../share/hajimu/LICENSE") || !regular(license))) {
        fprintf(stderr,"配布物のLICENSEが必要です。\n");
        return 1;
    }
    if (!copy_to(license,dest,"LICENSE-hajimu.txt")) return 1;
#endif
    for (int i=0;i<count;i++) {
        const char *file=resources[i], *base=file;
        for (const char *p=file;*p;p++) if (*p=='/' || *p=='\\') base=p+1;
        if (!*base || strchr(base,':') || !strcmp(base,ENTRY) || !copy_to(file,dest,base)) {
            fprintf(stderr,"素材をコピーできません。通常ファイルと名前の重複を確認してください: %s\n",file);
            return 1;
        }
    }
    if (!copy_to(host,dest,ENTRY)) {
        fprintf(stderr,"アプリの起動ファイルを書き込めません。\n");
        return 1;
    }
    printf("構築完了: %s/%s （フォルダ全体を配布してください）\n",dest,ENTRY);
    return 0;
}
