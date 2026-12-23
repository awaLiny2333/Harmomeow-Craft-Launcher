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
static void *mock_ctx;
static void *mock_current_ctx(void) { return mock_ctx; }
#define MEOW_QUADS_CURRENT_CTX mock_current_ctx
enum { LOG_APP, LOG_INFO, LOG_DOMAIN };
static const char LOG_TAG[]="MeowGlGuard";
static int logs;
static void OH_LOG_Print(int app,int level,int domain,const char *tag,const char *text, ...) {
    CHECK(app==LOG_APP && level==LOG_INFO && domain==LOG_DOMAIN && tag==LOG_TAG);
    if (strstr(text,"QUADS enabled for 1.16.5")) ++logs;
}
#include "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglquads.h"

static int state[65536], polyBack, omit, queries, lastKey, symbolCalls;
static const char *version, *missing;
static unsigned nextBufId = 100, boundEbo, eboFailSize, eboUploads;
static ptrdiff_t bufSizes[256];
static unsigned char bufData[256][sizeof(quads_indices[0])];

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
static void genBufs(int n,unsigned *ids) {
    CHECK(n==1 && ids);
    *ids=++nextBufId;
    CHECK(*ids<256);
    bufSizes[*ids]=0;
}
static void bindBuf(unsigned target,unsigned id) {
    if (target==0x8893) { boundEbo=id; state[0x8895]=(int)id; }
}
static void bufDataFn(unsigned target,ptrdiff_t size,const void *data,unsigned usage) {
    CHECK(target==0x8893 && usage==0x88E4 && boundEbo>0 && boundEbo<256);
    CHECK(size>0 && (size_t)size<=sizeof(bufData[0]) && data);
    ++eboUploads;
    bufSizes[boundEbo]=eboFailSize ? 0 : size;
    memcpy(bufData[boundEbo],data,(size_t)size);
}
static void getBufParam(unsigned target,unsigned pname,int *p) {
    CHECK(target==0x8893 && pname==0x8764 && boundEbo>0 && boundEbo<256);
    *p=(int)bufSizes[boundEbo];
}
static unsigned char isBuf(unsigned id) {
    return (unsigned char)(id>0 && id<256 && bufSizes[id]>0);
}
static void delBufs(int n,const unsigned *ids) {
    for (int i=0;i<n;++i) {
        if (ids[i]<256) bufSizes[ids[i]]=0;
        if (boundEbo==ids[i]) { boundEbo=0; state[0x8895]=0; }
    }
}
static void useProg(unsigned p) { state[0x8b8d]=(int)p; }
static void enableCap(unsigned c) { if (c<65536 && state[c]!=-1234) state[c]=1; }
static void disableCap(unsigned c) { if (c<65536 && state[c]!=-1234) state[c]=0; }

static int orig, multiOrig, converted, expectedFirst, expectedN, expectEbo;
static unsigned expectedMode;
static const void *held16[2], *held32[2];
static void draw(unsigned mode,int first,int n) {
    CHECK(mode==expectedMode && first==expectedFirst && n==expectedN); ++orig;
}
static void multiDraw(unsigned mode,const int *first,const int *count,int drawcount) {
    (void)mode; (void)first; (void)count; (void)drawcount; ++multiOrig;
}
static void other(void) {}
static void range(unsigned mode,unsigned start,unsigned end,int n,unsigned type,const void *data,int base) {
    int useShort=expectedN<=QUADS_SHORT_MAX_VERTICES;
    CHECK(mode==4 && start==0 && end==(unsigned)expectedN-1 && n==expectedN/4*6);
    CHECK(base==expectedFirst && type==(useShort ? 0x1403u : 0x1405u));
    int first=state[0x8e4f]==0x8e4d;
    static const unsigned corners[][6]={{0,1,3,1,2,3},{0,1,2,0,2,3}};
    const void *src=NULL;
    if (expectEbo) {
        CHECK(data==NULL && boundEbo>0 && boundEbo<256 && bufSizes[boundEbo]>0);
        src=bufData[boundEbo];
    } else {
        CHECK(data!=NULL && !boundEbo && !state[0x8895]);
        if (useShort) {
            if (held16[first]) CHECK(held16[first]==data);
            held16[first]=data;
        } else {
            if (held32[first]) CHECK(held32[first]==data);
            held32[first]=data;
        }
        src=data;
    }
    if (useShort) {
        const uint16_t *indices=src;
        for (int j=0;j<n;++j) CHECK(indices[j]==(uint16_t)(4u*(unsigned)(j/6)+corners[first][j%6]));
    } else {
        const unsigned *indices=src;
        for (int j=0;j<n;++j) CHECK(indices[j]==4u*(unsigned)(j/6)+corners[first][j%6]);
    }
    ++converted;
}
static int recursive;
static GlProc meow_gl_real_proc(const char *name) {
    ++symbolCalls;
    if (missing && !strcmp(name,missing)) return NULL;
    if (!strcmp(name,"glDrawArrays")) return recursive ? (GlProc)quads_draw : (GlProc)draw;
    if (!strcmp(name,"glDrawRangeElementsBaseVertex")) return (GlProc)range;
    if (!strcmp(name,"glGetString")) return (GlProc)strGL;
    if (!strcmp(name,"glGetIntegerv")) return (GlProc)get;
    if (!strcmp(name,"glGenBuffers")) return (GlProc)genBufs;
    if (!strcmp(name,"glBindBuffer")) return (GlProc)bindBuf;
    if (!strcmp(name,"glBufferData")) return (GlProc)bufDataFn;
    if (!strcmp(name,"glGetBufferParameteriv")) return (GlProc)getBufParam;
    if (!strcmp(name,"glIsBuffer")) return (GlProc)isBuf;
    return NULL;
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
    quads_gen_buffers=NULL; quads_bind_buffer=NULL; quads_buffer_data=NULL;
    quads_get_buffer_param=NULL; quads_is_buffer=NULL;
    memset(&quads_tls,0,sizeof(quads_tls));
    mock_ctx=NULL; boundEbo=0; eboFailSize=0; eboUploads=0;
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
    CHECK(!boundEbo); /* 绘制结束后必须还原 EBO 绑定为 0 */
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
    expectEbo=0;
    call(4,0,6,0); CHECK(!queries);
    call(7,-1,4,0); call(7,0,-1,0); call(7,0,0,0); call(7,0,5,0);
    call(7,INT_MAX-2,4,0); call(7,0,QUADS_MAX_VERTICES+4,0);
    CHECK(!queries);
    const char *versions[]={NULL,"","OpenGL ES 3.2","3.3","4.1","4.20","4.x"};
    for (unsigned i=0;i<sizeof versions/sizeof versions[0];++i) { version=versions[i]; call(7,0,4,0); }
    CHECK(!lastKey);
    version="4.2 (Compatibility Profile) Mesa 25.0.1";
    call(7,0,4,1); badState(0x8895,42); badState(0x8895,INT_MIN); call(7,3,8,1);
    call(7,INT_MAX-3,4,1); call(7,15,QUADS_SHORT_MAX_VERTICES,1); call(7,15,QUADS_MAX_VERTICES,1);
    badState(0x9126,1); badState(0xb33,9); badState(0xc40,0x1c01); badState(0xc40,0x1c02);
    badState(0x8e24,1); badState(0x8b8d,11); badState(0x825a,3); badState(0xb40,0x1b01);
    polyBack=0x1b01; call(7,0,4,0); polyBack=0x1b02;
    badState(0xb41,1); badState(0x8f9d,1); badState(0x8e4f,0);
    state[0x8e4f]=0x8e4d; call(7,5,QUADS_MAX_VERTICES,1); badState(0x8e4c,0);
    CHECK(held32[0]!=held32[1] && ((const unsigned*)held32[0])[2]==3 && ((const unsigned*)held32[1])[2]==2);
    version="4.6"; badState(0x8d69,1);
    for (unsigned i=0;i<sizeof keys/sizeof keys[0];++i) { omit=keys[i]; call(7,0,4,0); }
    omit=-1; call(7,0,4,0); omit=0;
    state[0x8e4f]=0x8e4e;

    /* 缓存与静态 GPU EBO 回归（带模拟 EGL 上下文与状态钩子）。 */
    QuadsBindBuffer hBind=(QuadsBindBuffer)quads_wrap("glBindBuffer",(GlProc)bindBuf);
    QuadsDeleteFn hDel=(QuadsDeleteFn)quads_wrap("glDeleteBuffers",(GlProc)delBufs);
    QuadsUIntFn hUse=(QuadsUIntFn)quads_wrap("glUseProgram",(GlProc)useProg);
    QuadsUIntFn hEn=(QuadsUIntFn)quads_wrap("glEnable",(GlProc)enableCap);
    QuadsUIntFn hDis=(QuadsUIntFn)quads_wrap("glDisable",(GlProc)disableCap);
    int ctx1=1, ctx2=2;
    mock_ctx=&ctx1; expectEbo=1; version="4.2 (Compatibility Profile) Mesa 25.0.1";
    call(7,0,16,1); CHECK(eboUploads==1);
    int qAfterFirst=queries;
    /* 连续绘制与无关状态（ARRAY_BUFFER / GL_BLEND）不得触发重复 GL 查询或重建 EBO。 */
    hBind(0x8892,77); hEn(0x0BE2);
    call(7,4,32,1); CHECK(queries==qAfterFirst && eboUploads==1);
    /* 大绘制首次创建 32-bit EBO，且仍不重复查询状态。 */
    call(7,0,QUADS_MAX_VERTICES,1); CHECK(queries==qAfterFirst && eboUploads==2);
    /* glUseProgram / glEnable(GL_POLYGON_SMOOTH) / EBO 绑定必须置脏并回退。 */
    hUse(5); call(7,0,16,0); CHECK(queries>qAfterFirst);
    hUse(0); call(7,0,16,1);
    hEn(0x0B41); call(7,0,16,0);
    hDis(0x0B41); call(7,0,16,1);
    hBind(0x8893,42); expectedMode=7; expectedFirst=0; expectedN=16;
    { int a=orig; entry(7,0,16); CHECK(orig==a+1 && boundEbo==42); }
    hBind(0x8893,0); call(7,0,16,1);
    /* 删除当前 EBO 后能自动重建。 */
    { unsigned oldEbo=quads_tls.ebo16[0]; CHECK(oldEbo>0); hDel(1,&oldEbo); call(7,0,16,1); CHECK(eboUploads==3); }
    /* 切换上下文时重建缓存与 EBO；EBO 分配失败时回退到客户端索引表。 */
    mock_ctx=&ctx2; eboFailSize=1; expectEbo=0;
    call(7,0,16,1); CHECK(eboUploads==4);

    /* glMultiDrawArrays(GL_QUADS) 允许着色器程序绑定并复用脏追踪缓存。 */
    eboFailSize=0; mock_ctx=&ctx1; expectEbo=1;
    QuadsMultiDrawArrays hMulti=(QuadsMultiDrawArrays)quads_wrap("glMultiDrawArrays",(GlProc)multiDraw);
    CHECK(hMulti==quads_multi_draw_arrays);
    hUse(17);
    {
        /* glDrawArrays 在 prog!=0 时仍须回退。 */
        call(7,0,8,0);
        int fs[3]={12,99,12}, cs[3]={8,0,8};
        int c0=converted, m0=multiOrig, q0=queries;
        expectedFirst=12; expectedN=8;
        hMulti(7,fs,cs,3);
        CHECK(converted==c0+2 && multiOrig==m0 && boundEbo==0);
        /* 连续调用不得重复查询 GL 状态；count==0 切片跳过。 */
        int q1=queries;
        hMulti(7,fs,cs,3);
        CHECK(converted==c0+4 && queries==q1 && queries>=q0);
        /* 非法切片必须整批回退原函数。 */
        int badCs[2]={8,5};
        hMulti(7,fs,badCs,2);
        CHECK(multiOrig==m0+1 && converted==c0+4);
        /* 绑定 EBO 时必须回退原函数。 */
        hBind(0x8893,42);
        hMulti(7,fs,cs,3);
        CHECK(multiOrig==m0+2 && boundEbo==42);
        hBind(0x8893,0);
        hUse(0);
    }
    mock_ctx=NULL;
    CHECK(logs==1);
    puts("QUADS target-on PASS"); return 0;
}
