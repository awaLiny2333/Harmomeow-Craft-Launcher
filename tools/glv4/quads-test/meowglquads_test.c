/* 独立 C11 宿主回归，使用正式头文件及生产环境变量，不链接 OpenGL。 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
typedef void (*GlProc)(void);
static GlProc meow_gl_real_proc(const char *name);
enum { LOG_APP, LOG_INFO, LOG_DOMAIN };
static const char LOG_TAG[]="MeowGlGuard";
static int logs;
static void OH_LOG_Print(int app,int level,int domain,const char *tag,const char *text) {
    CHECK(app==LOG_APP && level==LOG_INFO && domain==LOG_DOMAIN && tag==LOG_TAG);
    CHECK(strstr(text,"QUADS enabled for 1.16.5")); ++logs;
}
#include "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglquads.h"

static int state[65536], polyBack, omit, queries, lastKey, symbolCalls;
static const char *version, *missing;
static void get(unsigned key,int *p) {
    CHECK(key<65536 && state[key]!=-1234);
    CHECK(key!=0x8d69 || (version && version[2]>='3'));
    ++queries; lastKey=(int)key;
    if (omit==(int)key) return;
    *p=state[key];
    if (key==0x0b40 && omit!=-1) p[1]=polyBack;
}
static const unsigned char *strGL(unsigned key) {
    CHECK(key==0x1f02); ++queries; return (const unsigned char *)version;
}
static int orig, converted, expectedFirst, expectedN;
static unsigned expectedMode;
static const unsigned *held[2];
static void draw(unsigned mode,int first,int n) {
    CHECK(mode==expectedMode && first==expectedFirst && n==expectedN); ++orig;
}
static void other(void) {}
static void range(unsigned mode,unsigned start,unsigned end,int n,unsigned type,const void *data,int base) {
    CHECK(mode==4 && start==0 && end==(unsigned)expectedN-1 && n==expectedN/4*6);
    CHECK(base==expectedFirst && type==0x1405 && data && lastKey==0x8895 && !state[0x8895]);
    int first=state[0x8e4f]==0x8e4d;
    const unsigned *indices=data;
    if (held[first]) CHECK(held[first]==indices);
    held[first]=indices;
    static const unsigned corners[][6]={{0,1,3,1,2,3},{0,1,2,0,2,3}};
    for (int j=0;j<n;++j) CHECK(indices[j]==4u*(unsigned)(j/6)+corners[first][j%6]);
    ++converted;
}
static int recursive;
static GlProc meow_gl_real_proc(const char *name) {
    ++symbolCalls;
    if (missing && !strcmp(name,missing)) return NULL;
    if (!strcmp(name,"glDrawArrays")) return recursive ? (GlProc)quads_draw : (GlProc)draw;
    if (!strcmp(name,"glDrawRangeElementsBaseVertex")) return (GlProc)range;
    if (!strcmp(name,"glGetString")) return (GlProc)strGL;
    CHECK(!strcmp(name,"glGetIntegerv")); return (GlProc)get;
}
static const char *renderer="openglv4", *profile="compat";
static void config(const char *key,const char *value) {
#ifdef _WIN32
    CHECK(!_putenv_s(key,value ? value : ""));
#else
    CHECK(!(value ? setenv(key,value,1) : unsetenv(key)));
#endif
}
static QuadsDrawArrays entry;
static void start(const char *sw,int enabled) {
    /* 仅桩进程重置，模拟独立程序构造期。 */
    quads_original=NULL; quads_get=NULL; quads_range=NULL; quads_string=NULL;
    config("MEOW_GL_QUADS",sw); config("MEOWCRAFT_RENDERER",renderer); config("MEOWCRAFT_GL_PROFILE",profile);
    orig=converted=queries=logs=0;
    quads_init();
    entry=(QuadsDrawArrays)quads_wrap("glDrawArrays",(GlProc)draw);
    CHECK(entry==(enabled ? quads_draw : draw));
    CHECK(!queries && logs==enabled);
    CHECK(quads_wrap("glDrawArrays",other)==other);
    CHECK(!quads_wrap("glDrawArrays",NULL));
    CHECK(quads_wrap("glDrawElements",(GlProc)draw)==(GlProc)draw);
}
static void call(unsigned mode,int first,int n,int change) {
    expectedMode=mode; expectedFirst=first; expectedN=n;
    int a=orig,b=converted;
    entry(mode,first,n);
    CHECK(orig==a+1-change && converted==b+change);
}
static void badState(int key,int bad) {
    int saved=state[key]; state[key]=bad; call(7,0,4,0); state[key]=saved;
}
int main(int argc,char **argv) {
    CHECK(argc==2);
    if (!strcmp(argv[1],"off")) {
        CHECK(!MEOW_QUADS_TARGET); start("1.16.5",0); call(7,0,4,0); CHECK(!queries && !symbolCalls);
        puts("QUADS target-off PASS"); return 0;
    }
    CHECK(!strcmp(argv[1],"on") && MEOW_QUADS_TARGET);
    start(NULL,0); start("",0); start("0",0); start("1",0); start("1.16.4",0); start("1.16.5:2",0);
    renderer=NULL; start("1.16.5",0); renderer="gl4es"; start("1.16.5",0); renderer="openglv4";
    profile=NULL; start("1.16.5",0); profile="core"; start("1.16.5",0); profile="compat"; CHECK(!symbolCalls);
    const char *symbols[]={"glDrawArrays","glDrawRangeElementsBaseVertex","glGetIntegerv","glGetString"};
    for (int i=0;i<4;++i) { missing=symbols[i]; start("1.16.5",0); }
    missing=NULL; recursive=1; start("1.16.5",0); recursive=0;
    start("1.16.5",1);
    for (int i=0;i<65536;++i) state[i]=-1234;
    const int keys[]={0x9126,0xb33,0xc40,0x8e24,0x8b8d,0x825a,0xb40,0xb41,0x8f9d,0x8d69,0x8e4f,0x8e4c,0x8895};
    for (unsigned i=0;i<sizeof keys/sizeof keys[0];++i) state[keys[i]]=0;
    state[0x9126]=2; state[0xc40]=0x1c00; polyBack=state[0xb40]=0x1b02;
    state[0x8e4f]=0x8e4e; state[0x8e4c]=1;
    call(4,0,6,0); CHECK(!queries);
    call(7,-1,4,0); call(7,0,-1,0); call(7,0,0,0); call(7,0,5,0);
    call(7,INT_MAX-2,4,0); call(7,0,QUADS_MAX_VERTICES+4,0);
    CHECK(!queries);
    const char *versions[]={NULL,"","OpenGL ES 3.2","3.3","4.1","4.20","4.x"};
    for (unsigned i=0;i<sizeof versions/sizeof versions[0];++i) { version=versions[i]; call(7,0,4,0); }
    CHECK(!lastKey);
    version="4.2 (Compatibility Profile) Mesa 25.0.1";
    call(7,0,4,1); badState(0x8895,42); badState(0x8895,INT_MIN); call(7,3,8,1);
    call(7,INT_MAX-3,4,1); call(7,15,QUADS_MAX_VERTICES,1);
    badState(0x9126,1); badState(0xb33,9); badState(0xc40,0x1c01); badState(0xc40,0x1c02);
    badState(0x8e24,1); badState(0x8b8d,11); badState(0x825a,3); badState(0xb40,0x1b01);
    polyBack=0x1b01; call(7,0,4,0); polyBack=0x1b02;
    badState(0xb41,1); badState(0x8f9d,1); badState(0x8e4f,0);
    state[0x8e4f]=0x8e4d; call(7,5,QUADS_MAX_VERTICES,1); badState(0x8e4c,0);
    CHECK(held[0]!=held[1] && held[0][2]==3 && held[1][2]==2);
    version="4.6"; badState(0x8d69,1);
    for (unsigned i=0;i<sizeof keys/sizeof keys[0];++i) { omit=keys[i]; call(7,0,4,0); }
    omit=-1; call(7,0,4,0); omit=0;
    CHECK(logs==1);
    puts("QUADS target-on PASS"); return 0;
}
