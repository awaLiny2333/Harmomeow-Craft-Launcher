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
enum { LOG_APP, LOG_INFO, LOG_WARN, LOG_DOMAIN };
static const char LOG_TAG[]="MeowGlGuard";
static int logs;
static void OH_LOG_Print(int app,int level,int domain,const char *tag,const char *text, ...) {
    CHECK(app==LOG_APP && (level==LOG_INFO || level==LOG_WARN) && domain==LOG_DOMAIN && tag==LOG_TAG);
    if (level==LOG_INFO && strstr(text,"guard: GLv4 compatibility QUADS enabled")) ++logs;
}
#include "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglquads.h"

static int state[65536], polyBack, omit, queries, lastKey, symbolCalls;
static const char *version, *missing;
static unsigned nextBufId = 100, boundEbo, boundArray, boundIndirect, boundCopyWrite, eboFailSize, eboUploads;
static unsigned boundVao, vaoEboMap[64];
static int mdiOrig, mdeiCalls, lastMdeiDc;
static unsigned lastMdeiType;
static uint32_t lastMdeiCmds[8][5];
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
    if (target==0x8893) { boundEbo=id; state[0x8895]=(int)id; if (boundVao<64) vaoEboMap[boundVao]=id; }
    else if (target==0x8892) boundArray=id;
    else if (target==0x8F3F) boundIndirect=id;
    else if (target==0x8F37) boundCopyWrite=id;
}
static void bufDataFn(unsigned target,ptrdiff_t size,const void *data,unsigned usage) {
    unsigned id = target==0x8893 ? boundEbo : target==0x8892 ? boundArray : target==0x8F3F ? boundIndirect : boundCopyWrite;
    if (target==0x8893) {
        CHECK(usage==0x88E4 && id>0 && id<256);
        CHECK(size>0 && (size_t)size<=sizeof(bufData[0]) && data);
        ++eboUploads;
        bufSizes[id]=eboFailSize ? 0 : size;
        memcpy(bufData[id],data,(size_t)size);
    } else if (id>0 && id<256 && size>=0 && (size_t)size<=sizeof(bufData[0])) {
        bufSizes[id]=size;
        if (data && size>0) memcpy(bufData[id],data,(size_t)size);
    }
}
static void bufSubDataFn(unsigned target,ptrdiff_t off,ptrdiff_t size,const void *data) {
    unsigned id = target==0x8892 ? boundArray : target==0x8F3F ? boundIndirect : boundCopyWrite;
    if (id>0 && id<256 && data && off>=0 && size>=0 && (size_t)(off+size)<=sizeof(bufData[0])) {
        memcpy(bufData[id]+off,data,(size_t)size);
    }
}
static void namedBufDataFn(unsigned buf,ptrdiff_t size,const void *data,unsigned usage) {
    (void)buf; (void)size; (void)data; (void)usage;
}
static void namedBufSubDataFn(unsigned buf,ptrdiff_t offset,ptrdiff_t size,const void *data) {
    (void)buf; (void)offset; (void)size; (void)data;
}
static void bufferStorageFn(unsigned target,ptrdiff_t size,const void *data,unsigned flags) {
    (void)target; (void)size; (void)data; (void)flags;
}
static void namedBufStorageFn(unsigned buf,ptrdiff_t size,const void *data,unsigned flags) {
    (void)buf; (void)size; (void)data; (void)flags;
}
static void copyBufSubDataFn(unsigned rt,unsigned wt,ptrdiff_t ro,ptrdiff_t wo,ptrdiff_t sz) {
    (void)rt; (void)wt; (void)ro; (void)wo; (void)sz;
}
static void copyNamedBufSubDataFn(unsigned rb,unsigned wb,ptrdiff_t ro,ptrdiff_t wo,ptrdiff_t sz) {
    (void)rb; (void)wb; (void)ro; (void)wo; (void)sz;
}
static void clearBufDataFn(unsigned t,unsigned ifmt,unsigned fmt,unsigned type,const void *d) {
    (void)t; (void)ifmt; (void)fmt; (void)type; (void)d;
}
static void clearBufSubDataFn(unsigned t,unsigned ifmt,ptrdiff_t off,ptrdiff_t sz,
                              unsigned fmt,unsigned type,const void *d) {
    (void)t; (void)ifmt; (void)off; (void)sz; (void)fmt; (void)type; (void)d;
}
static void clearNamedBufDataFn(unsigned b,unsigned ifmt,unsigned fmt,unsigned type,const void *d) {
    (void)b; (void)ifmt; (void)fmt; (void)type; (void)d;
}
static void clearNamedBufSubDataFn(unsigned b,unsigned ifmt,ptrdiff_t off,ptrdiff_t sz,
                                   unsigned fmt,unsigned type,const void *d) {
    (void)b; (void)ifmt; (void)off; (void)sz; (void)fmt; (void)type; (void)d;
}
static void invalidateBufFn(unsigned b) { (void)b; }
static void invalidateBufSubFn(unsigned b,ptrdiff_t off,ptrdiff_t len) { (void)b; (void)off; (void)len; }
static void flushMapRangeFn(unsigned t,ptrdiff_t off,ptrdiff_t len) { (void)t; (void)off; (void)len; }
static unsigned char unmapBufFn(unsigned t) { (void)t; return 1; }
static void bindBufBaseFn(unsigned t,unsigned idx,unsigned b) { (void)t; (void)idx; (void)b; }
static void bindBufRangeFn(unsigned t,unsigned idx,unsigned b,ptrdiff_t off,ptrdiff_t sz) {
    (void)t; (void)idx; (void)b; (void)off; (void)sz;
}
static void *mapBufFn(unsigned target,unsigned access) { (void)target; (void)access; return NULL; }
static void *mapRangeBufFn(unsigned buffer,ptrdiff_t offset,ptrdiff_t length,unsigned access) {
    (void)buffer; (void)offset; (void)length; (void)access; return NULL;
}
static void mdiOrigFn(unsigned mode,const void *indirect,int dc,int stride) {
    (void)mode; (void)indirect; (void)dc; (void)stride; ++mdiOrig;
}
static void mdeiFn(unsigned mode,unsigned type,const void *indirect,int dc,int stride) {
    CHECK(mode==4 && indirect==NULL && stride==0 && dc>0 && dc<=8);
    CHECK(boundEbo>0 && boundIndirect>0 && boundIndirect<256);
    CHECK(bufSizes[boundIndirect]>=(ptrdiff_t)(dc*5*(int)sizeof(uint32_t)));
    lastMdeiDc=dc; lastMdeiType=type;
    memcpy(lastMdeiCmds,bufData[boundIndirect],(size_t)dc*5u*sizeof(uint32_t));
    ++mdeiCalls;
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
static void bindVao(unsigned v) { boundVao=v; boundEbo=v<64 ? vaoEboMap[v] : 0; state[0x8895]=(int)boundEbo; }
static void popAttribFn(void) {}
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
static int drawElemCalls, beginCalls, endCalls;
static void drawElemMock(unsigned mode,int count,unsigned type,const void *idx) {
    CHECK(mode==4 && count==6 && type==0x1405 && idx==(const void *)0x1234); ++drawElemCalls;
}
static void beginMock(unsigned mode) { CHECK(mode==7); ++beginCalls; }
static void endMock(void) { ++endCalls; }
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
    if (!strcmp(name,"glDrawElements")) return (GlProc)drawElemMock;
    if (!strcmp(name,"glBegin")) return (GlProc)beginMock;
    if (!strcmp(name,"glEnd")) return (GlProc)endMock;
    if (!strcmp(name,"glGetString")) return (GlProc)strGL;
    if (!strcmp(name,"glGetIntegerv")) return (GlProc)get;
    if (!strcmp(name,"glGenBuffers")) return (GlProc)genBufs;
    if (!strcmp(name,"glBindBuffer")) return (GlProc)bindBuf;
    if (!strcmp(name,"glBufferData")) return (GlProc)bufDataFn;
    if (!strcmp(name,"glBufferSubData")) return (GlProc)bufSubDataFn;
    if (!strcmp(name,"glGetBufferParameteriv")) return (GlProc)getBufParam;
    if (!strcmp(name,"glIsBuffer")) return (GlProc)isBuf;
    if (!strcmp(name,"glDeleteBuffers")) return (GlProc)delBufs;
    if (!strcmp(name,"glMultiDrawElementsIndirect")) return (GlProc)mdeiFn;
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
    quads_buffer_sub_data=NULL;
    quads_get_buffer_param=NULL; quads_is_buffer=NULL; quads_mdei=NULL;
    quads_delete_buffers=NULL;
    quads_multi_logged=0; quads_mdi_logged=0; quads_mdi_fallback_logged=0;
    quads_reset_mdi_gl_state();
    memset(&quads_tls,0,sizeof(quads_tls));
    mock_ctx=NULL; boundEbo=0; boundArray=0; boundIndirect=0; boundCopyWrite=0; boundVao=0;
    memset(vaoEboMap,0,sizeof(vaoEboMap));
    eboFailSize=0; eboUploads=0; mdiOrig=0; mdeiCalls=0; lastMdeiDc=0; lastMdeiType=0;
    config("MEOW_GL_QUADS",sw); config("MEOWCRAFT_RENDERER",renderer); config("MEOWCRAFT_GL_PROFILE",profile);
    orig=converted=queries=logs=0;
    quads_init();
    entry=(QuadsDrawArrays)quads_wrap("glDrawArrays",(GlProc)draw);
    CHECK(entry==(enabled ? quads_draw : draw));
    CHECK(!queries && logs==enabled);
    CHECK(quads_wrap("glDrawArrays",other)==other);
    CHECK(!quads_wrap("glDrawArrays",NULL));
    CHECK(quads_wrap("glDrawElements",(GlProc)draw)==(enabled ? (GlProc)quads_hook_draw_elements : (GlProc)draw));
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
        CHECK(!MEOW_QUADS_TARGET); start("1",0);
        CHECK(!quads_active()); CHECK(!quads_take_draw_dirty());
        call(7,0,4,0); CHECK(!queries && !symbolCalls);
        puts("QUADS target-off PASS"); return 0;
    }
    CHECK(!strcmp(argv[1],"on") && MEOW_QUADS_TARGET);
    /* 布尔开关：仅 "1" 开；未设/空/0/其它（含旧版曾接受的 1.16.5 这类值）都关。 */
    start(NULL,0);
    static const char *const rejected_switches[]={"", "0", "off", "true", " 1", "1.16.5"};
    for (unsigned i=0;i<sizeof rejected_switches/sizeof rejected_switches[0];++i) {
        start(rejected_switches[i],0);
    }
    renderer=NULL; start("1",0); renderer="gl4es"; start("1",0); renderer="openglv4";
    profile=NULL; start("1",0); profile="core"; start("1",0); profile="compat"; CHECK(!symbolCalls);
    const char *symbols[]={"glDrawArrays","glDrawRangeElementsBaseVertex","glGetIntegerv","glGetString"};
    for (int i=0;i<4;++i) { missing=symbols[i]; start("1",0); }
    missing=NULL; recursive=1; start("1",0); recursive=0;
    start("1",1);
    CHECK(quads_active());
    CHECK(!quads_take_draw_dirty());
    quads_note_draw();
    CHECK(quads_take_draw_dirty());
    CHECK(!quads_take_draw_dirty());
    QuadsDrawElements hElem=(QuadsDrawElements)quads_wrap("glDrawElements",(GlProc)drawElemMock);
    CHECK(hElem==(QuadsDrawElements)quads_hook_draw_elements);
    CHECK(!quads_take_draw_dirty());
    hElem(4,6,0x1405,(const void *)0x1234);
    CHECK(drawElemCalls==1 && quads_take_draw_dirty());
    QuadsUIntFn hBegin=(QuadsUIntFn)quads_wrap("glBegin",(GlProc)beginMock);
    QuadsVoidFn hEnd=(QuadsVoidFn)quads_wrap("glEnd",(GlProc)endMock);
    CHECK(hBegin && hEnd && !quads_take_draw_dirty());
    hBegin(7); CHECK(!quads_take_draw_dirty());
    hEnd(); CHECK(beginCalls==1 && endCalls==1 && quads_take_draw_dirty());
    for (int i=0;i<65536;++i) state[i]=-1234;
    const int keys[]={0x9126,0xb33,0xc40,0x8e24,0x8b8d,0x825a,0xb40,0xb41,0x8f9d,0x8d69,0x8e4f,0x8e4c,0x8895};
    for (unsigned i=0;i<sizeof keys/sizeof keys[0];++i) state[keys[i]]=0;
    state[0x9126]=2; state[0xc40]=0x1c00; polyBack=state[0xb40]=0x1b02;
    state[0x8e4f]=0x8e4e; state[0x8e4c]=1;
    expectEbo=0;
    call(4,0,6,0); CHECK(!queries); CHECK(quads_take_draw_dirty());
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
    /* 默认 O2 开启（MEOW_GL_QUADS_PROG!=0）：prog!=0 也允许转换；关闭时才回退。 */
    badState(0x8e24,1); badState(0x825a,3); badState(0xb40,0x1b01);
    { int saved=state[0x8b8d]; state[0x8b8d]=11; call(7,0,4,1);
      quads_allow_prog_draw=0; call(7,0,4,0); quads_allow_prog_draw=1; state[0x8b8d]=saved; }
    polyBack=0x1b01; call(7,0,4,0); polyBack=0x1b02;
    badState(0xb41,1); badState(0x8f9d,1); badState(0x8e4f,0);
    state[0x8e4f]=0x8e4d; call(7,5,QUADS_MAX_VERTICES,1); badState(0x8e4c,0);
    CHECK(held32[0]!=held32[1] && ((const unsigned*)held32[0])[2]==3 && ((const unsigned*)held32[1])[2]==2);
    version="4.6"; badState(0x8d69,1);
    for (unsigned i=0;i<sizeof keys/sizeof keys[0];++i) {
        if (keys[i]==0x8b8d && quads_allow_prog_draw) continue;
        omit=keys[i]; call(7,0,4,0);
    }
    omit=-1; call(7,0,4,0); omit=0;
    state[0x8e4f]=0x8e4e;

    /* 缓存与静态 GPU EBO 回归（带模拟 EGL 上下文与状态钩子）。 */
    QuadsBindBuffer hBind=(QuadsBindBuffer)quads_wrap("glBindBuffer",(GlProc)bindBuf);
    QuadsDeleteFn hDel=(QuadsDeleteFn)quads_wrap("glDeleteBuffers",(GlProc)delBufs);
    QuadsUIntFn hUse=(QuadsUIntFn)quads_wrap("glUseProgram",(GlProc)useProg);
    QuadsUIntFn hBindVao=(QuadsUIntFn)quads_wrap("glBindVertexArray",(GlProc)bindVao);
    QuadsVoidFn hPopAttrib=(QuadsVoidFn)quads_wrap("glPopAttrib",(GlProc)popAttribFn);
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
    /* O1 回归：连续 glUseProgram 切换 + QUADS draw 必须 0 额外 glGetIntegerv（不排空 glthread）。 */
    hUse(5); call(7,0,16,1); CHECK(queries==qAfterFirst);
    quads_allow_prog_draw=0; call(7,0,16,0); CHECK(queries==qAfterFirst);
    hUse(0); call(7,0,16,1); CHECK(queries==qAfterFirst);
    quads_allow_prog_draw=1;
    /* O1 回归：跨 VAO EBO 缓存命中时 0 查询；首次见新 VAO 仅查 1 次 EBO；glPopAttrib 全量重查。 */
    hBindVao(1); hBind(0x8893,42); expectedMode=7; expectedFirst=0; expectedN=16;
    { int a=orig; entry(7,0,16); CHECK(orig==a+1 && boundEbo==42 && queries==qAfterFirst); }
    hBindVao(2); call(7,0,16,1); CHECK(queries==qAfterFirst+1);
    int qAfterVao2=queries;
    hBindVao(1); { int a=orig; entry(7,0,16); CHECK(orig==a+1 && boundEbo==42 && queries==qAfterVao2); }
    hBindVao(2); call(7,0,16,1); CHECK(queries==qAfterVao2);
    hBindVao(1); hBind(0x8893,0); call(7,0,16,1); CHECK(queries==qAfterVao2);
    hPopAttrib(); call(7,0,16,1); CHECK(queries>qAfterVao2);
    /* 细粒度脏位：glEnable(GL_POLYGON_SMOOTH) 仅查 POLYGON 桶（2 次），不查其余 8 项。 */
    int qBeforePoly=queries;
    hEn(0x0B41); call(7,0,16,0); CHECK(queries==qBeforePoly+2);
    hDis(0x0B41); call(7,0,16,1); CHECK(queries==qBeforePoly+4);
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
        /* O2 开启时 glDrawArrays 在 prog!=0 也转换；关闭 MEOW_GL_QUADS_PROG 时回退。 */
        call(7,0,8,1);
        quads_allow_prog_draw=0; call(7,0,8,0); quads_allow_prog_draw=1;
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

    /* glMultiDrawArraysIndirect(GL_QUADS) 镜像转换、失效与上下文切换回归。 */
    {
        QuadsBufferData hBufData=(QuadsBufferData)quads_wrap("glBufferData",(GlProc)bufDataFn);
        QuadsBufferSubData hBufSub=(QuadsBufferSubData)quads_wrap("glBufferSubData",(GlProc)bufSubDataFn);
        QuadsNamedBufferData hNamedData=(QuadsNamedBufferData)quads_wrap("glNamedBufferData",(GlProc)namedBufDataFn);
        QuadsCopyBufferSubData hCopy=(QuadsCopyBufferSubData)quads_wrap("glCopyBufferSubData",(GlProc)copyBufSubDataFn);
        QuadsMapBuffer hMap=(QuadsMapBuffer)quads_wrap("glMapBuffer",(GlProc)mapBufFn);
        QuadsMultiDrawArraysIndirect hMdi=(QuadsMultiDrawArraysIndirect)quads_wrap("glMultiDrawArraysIndirectARB",(GlProc)mdiOrigFn);
        CHECK(hMdi==quads_multi_draw_arrays_indirect);
        hUse(17);
        uint32_t cmds[2][4]={{152u,1u,16u,3u},{0u,1u,0u,4u}};
        /* Sodium 顺序：先绑 DRAW_INDIRECT_BUFFER，再经 ARRAY_BUFFER 上传。 */
        hBind(0x8F3F,77);
        hBind(0x8892,77);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds),cmds,0x88E0);
        int q0=queries, m0=mdeiCalls, o0=mdiOrig;
        hMdi(7,(const void *)0,2,0);
        CHECK(mdeiCalls==m0+1 && mdiOrig==o0 && boundEbo==0 && boundIndirect==77);
        CHECK(lastMdeiDc==2 && lastMdeiType==0x1403u);
        CHECK(lastMdeiCmds[0][0]==228u && lastMdeiCmds[0][1]==1u && lastMdeiCmds[0][2]==0u && lastMdeiCmds[0][3]==16u && lastMdeiCmds[0][4]==3u);
        CHECK(lastMdeiCmds[1][0]==0u && lastMdeiCmds[1][1]==1u && lastMdeiCmds[1][2]==0u && lastMdeiCmds[1][3]==0u && lastMdeiCmds[1][4]==4u);
        /* 连续调用复用脏缓存，不触发重复查询。 */
        int q1=queries;
        hMdi(7,(const void *)0,2,0);
        CHECK(mdeiCalls==m0+2 && queries==q1 && queries>=q0);
        /* glBufferSubData 局部更新镜像（第二条改为 4 顶点）。 */
        uint32_t patch[4]={4u,2u,20u,5u};
        hBufSub(0x8892,16,(ptrdiff_t)sizeof(patch),patch);
        hMdi(7,(const void *)0,2,0);
        CHECK(mdeiCalls==m0+3 && lastMdeiCmds[1][0]==6u && lastMdeiCmds[1][1]==2u && lastMdeiCmds[1][3]==20u && lastMdeiCmds[1][4]==5u);
        /* 大顶点数量应切换到 32-bit 索引类型 0x1405。 */
        uint32_t bigCmd[4]={(uint32_t)QUADS_MAX_VERTICES,1u,0u,0u};
        hBufData(0x8F3F,(ptrdiff_t)sizeof(bigCmd),bigCmd,0x88E0);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdeiCalls==m0+4 && lastMdeiType==0x1405u && lastMdeiCmds[0][0]==(uint32_t)QUADS_MAX_VERTICES/4u*6u);
        /* 非法 stride / 越界偏移回退原函数。 */
        hMdi(7,(const void *)0,1,12);
        hMdi(7,(const void *)16,1,0);
        CHECK(mdiOrig==o0+2 && mdeiCalls==m0+4);
        /* glMapBuffer / glCopyBufferSubData / glNamedBufferData 写入 tracked_buf 后必须失效回退。 */
        hMap(0x8F3F,0x88B9); hMdi(7,(const void *)0,1,0); CHECK(mdiOrig==o0+3);
        hBufData(0x8F3F,(ptrdiff_t)sizeof(bigCmd),bigCmd,0x88E0);
        hBind(0x8F37,77); hCopy(0x8F36,0x8F37,0,0,16); hMdi(7,(const void *)0,1,0); CHECK(mdiOrig==o0+4);
        hBufData(0x8F3F,(ptrdiff_t)sizeof(bigCmd),bigCmd,0x88E0);
        hNamedData(77,(ptrdiff_t)sizeof(bigCmd),bigCmd,0x88E0); hMdi(7,(const void *)0,1,0); CHECK(mdiOrig==o0+5);
        /* 上下文切换必须清空 tracked_buf / elem_cmd_buf 并回退原函数。 */
        hBufData(0x8F3F,(ptrdiff_t)sizeof(bigCmd),bigCmd,0x88E0);
        mock_ctx=&ctx2;
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+6 && quads_mdi.tracked_buf==0 && quads_mdi.elem_cmd_buf==0);
        mock_ctx=&ctx1;
        hUse(0);
    }

    /* 评审收尾新增：首次 MDI / 换上下文不丢影子、无 EGLContext 仍转换、写入口钩子失效。 */
    {
        QuadsBufferData hBufData=(QuadsBufferData)quads_wrap("glBufferData",(GlProc)bufDataFn);
        QuadsBufferData hBufDataArb=(QuadsBufferData)quads_wrap("glBufferDataARB",(GlProc)bufDataFn);
        QuadsClearBufferData hClear=(QuadsClearBufferData)quads_wrap("glClearBufferData",(GlProc)clearBufDataFn);
        QuadsClearBufferSubData hClearSub=(QuadsClearBufferSubData)quads_wrap("glClearBufferSubData",(GlProc)clearBufSubDataFn);
        QuadsClearNamedBufferData hClearNamed=(QuadsClearNamedBufferData)quads_wrap("glClearNamedBufferData",(GlProc)clearNamedBufDataFn);
        QuadsClearNamedBufferSubData hClearNamedSub=(QuadsClearNamedBufferSubData)quads_wrap("glClearNamedBufferSubData",(GlProc)clearNamedBufSubDataFn);
        QuadsCopyNamedBufferSubData hCopyNamed=(QuadsCopyNamedBufferSubData)quads_wrap("glCopyNamedBufferSubData",(GlProc)copyNamedBufSubDataFn);
        QuadsInvalidateBufferData hInv=(QuadsInvalidateBufferData)quads_wrap("glInvalidateBufferData",(GlProc)invalidateBufFn);
        QuadsInvalidateBufferSubData hInvSub=(QuadsInvalidateBufferSubData)quads_wrap("glInvalidateBufferSubData",(GlProc)invalidateBufSubFn);
        QuadsFlushMappedBufferRange hFlushMap=(QuadsFlushMappedBufferRange)quads_wrap("glFlushMappedBufferRange",(GlProc)flushMapRangeFn);
        QuadsFlushMappedBufferRange hFlushNamedMap=(QuadsFlushMappedBufferRange)quads_wrap("glFlushMappedNamedBufferRange",(GlProc)flushMapRangeFn);
        QuadsUnmapBuffer hUnmap=(QuadsUnmapBuffer)quads_wrap("glUnmapBuffer",(GlProc)unmapBufFn);
        QuadsUnmapBuffer hUnmapNamed=(QuadsUnmapBuffer)quads_wrap("glUnmapNamedBuffer",(GlProc)unmapBufFn);
        QuadsBindBufferBase hBindBase=(QuadsBindBufferBase)quads_wrap("glBindBufferBase",(GlProc)bindBufBaseFn);
        QuadsBindBufferRange hBindRange=(QuadsBindBufferRange)quads_wrap("glBindBufferRange",(GlProc)bindBufRangeFn);
        QuadsMapBuffer hMapArb=(QuadsMapBuffer)quads_wrap("glMapBufferARB",(GlProc)mapBufFn);
        QuadsNamedBufferData hNamedDataExt=(QuadsNamedBufferData)quads_wrap("glNamedBufferDataEXT",(GlProc)namedBufDataFn);
        QuadsBufferStorage hBufStorageExt=(QuadsBufferStorage)quads_wrap("glBufferStorageEXT",(GlProc)bufferStorageFn);
        QuadsNamedBufferSubData hNamedSubDataExt=(QuadsNamedBufferSubData)quads_wrap("glNamedBufferSubDataEXT",(GlProc)namedBufSubDataFn);
        QuadsNamedBufferData hNamedStorageExt=(QuadsNamedBufferData)quads_wrap("glNamedBufferStorageEXT",(GlProc)namedBufStorageFn);
        QuadsMapBuffer hMapNamedExt=(QuadsMapBuffer)quads_wrap("glMapNamedBufferEXT",(GlProc)mapBufFn);
        QuadsMapBufferRange hMapNamedRangeExt=(QuadsMapBufferRange)quads_wrap("glMapNamedBufferRangeEXT",(GlProc)mapRangeBufFn);
        QuadsUnmapBuffer hUnmapArb=(QuadsUnmapBuffer)quads_wrap("glUnmapBufferARB",(GlProc)unmapBufFn);
        QuadsUnmapBuffer hUnmapNamedExt=(QuadsUnmapBuffer)quads_wrap("glUnmapNamedBufferEXT",(GlProc)unmapBufFn);
        QuadsFlushMappedBufferRange hFlushNamedMapExt=(QuadsFlushMappedBufferRange)quads_wrap("glFlushMappedNamedBufferRangeEXT",(GlProc)flushMapRangeFn);
        CHECK(hBufDataArb && hClear && hClearSub && hClearNamed && hClearNamedSub && hCopyNamed && hInv && hInvSub &&
              hFlushMap && hFlushNamedMap && hUnmap && hUnmapNamed && hBindBase && hBindRange && hMapArb && hNamedDataExt &&
              hBufStorageExt && hNamedSubDataExt && hNamedStorageExt && hMapNamedExt && hMapNamedRangeExt &&
              hUnmapArb && hUnmapNamedExt && hFlushNamedMapExt);
        QuadsMultiDrawArraysIndirect hMdi=(QuadsMultiDrawArraysIndirect)quads_wrap("glMultiDrawArraysIndirect",(GlProc)mdiOrigFn);
        CHECK(hMdi==quads_multi_draw_arrays_indirect);
        int ctx3=3, ctx4=4;
        uint32_t cmds1[1][4]={{8u,1u,2u,4u}};
        uint32_t cmds2[1][4]={{16u,1u,0u,0u}};
        /* 该线程此前从未在 ctx3 下绘制：先 bind/upload 再首次 MDI，必须转换。 */
        mock_ctx=&ctx3;
        hBind(0x8F3F,88);
        hBind(0x8892,88);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        int m0=mdeiCalls, o0=mdiOrig;
        hMdi(7,(const void *)0,1,0);
        CHECK(mdeiCalls==m0+1 && mdiOrig==o0 && boundEbo==0);
        /* 换到 ctx4 后先 bind/upload 再 MDI：不得在 MDI 调用点清掉刚建的影子。 */
        mock_ctx=&ctx4;
        hBind(0x8F3F,90);
        hBind(0x8892,90);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds2),cmds2,0x88E0);
        m0=mdeiCalls; o0=mdiOrig;
        hMdi(7,(const void *)0,1,0);
        CHECK(mdeiCalls==m0+1 && mdiOrig==o0 && boundEbo==0);
        /* ARB 上传仍更新影子并转换。 */
        hBufDataArb(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        m0=mdeiCalls;
        hMdi(7,(const void *)0,1,0);
        CHECK(mdeiCalls==m0+1 && lastMdeiCmds[0][0]==12u);
        /* Clear / Invalidate / CopyNamed 写 tracked_buf 后必须失效并回退原函数。 */
        hClear(0x8892,0x8229u,0x1908u,0x1406u,NULL);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+1 && mdeiCalls==m0+1);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        m0=mdeiCalls; hMdi(7,(const void *)0,1,0); CHECK(mdeiCalls==m0+1);
        hInv(90);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+2 && mdeiCalls==m0+1);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hCopyNamed(0u,90u,0,0,16);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+3);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hClearSub(0x8892,0x8229u,0,16,0x1908u,0x1406u,NULL);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+4);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hClearNamed(90u,0x8229u,0x1908u,0x1406u,NULL);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+5);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hClearNamedSub(90u,0x8229u,0,16,0x1908u,0x1406u,NULL);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+6);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hInvSub(90u,0,16);
        hMdi(7,(const void *)0,1,0);
        CHECK(mdiOrig==o0+7);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hFlushMap(0x8892,0,16); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hFlushNamedMap(90u,0,16); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hUnmap(0x8892); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hUnmapNamed(90u); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hMapArb(0x8892,0x88B9); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hNamedDataExt(90u,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0); CHECK(!quads_mdi.shadow_valid);
        /* 其余 EXT / paired 写入口：逐项重新上传影子后断言失效。 */
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hBufStorageExt(0x8F3F,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hNamedSubDataExt(90u,0,(ptrdiff_t)sizeof(cmds1),cmds1); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hNamedStorageExt(90u,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hMapNamedExt(90u,0x88B9); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hMapNamedRangeExt(90u,0,16,0x88B9); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hFlushNamedMapExt(90u,0,16); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hUnmapArb(0x8F3F); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hUnmapNamedExt(90u); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        /* 只读 UBO 绑定（base/range）不应失效影子；SSBO/XFB/AC 写目标绑定必须失效。 */
        hBindBase(0x8A11u,0,90u); CHECK(quads_mdi.shadow_valid);
        hBindRange(0x8A11u,0,90u,0,16); CHECK(quads_mdi.shadow_valid);
        hBindBase(0x90D2u,0,90u); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hBindBase(0x92C0u,0,90u); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hBindRange(0x8C8Eu,0,90u,0,16); CHECK(!quads_mdi.shadow_valid);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        hBindRange(0x92C0u,0,90u,0,16); CHECK(!quads_mdi.shadow_valid);
        /* 上下文探测返回 NULL 时仍应转换：走临时 EBO/命令缓冲，绘制后删除。 */
        mock_ctx=NULL;
        hBind(0x8F3F,91);
        hBind(0x8892,91);
        hBufData(0x8892,(ptrdiff_t)sizeof(cmds1),cmds1,0x88E0);
        m0=mdeiCalls; o0=mdiOrig;
        hMdi(7,(const void *)0,1,0);
        CHECK(mdeiCalls==m0+1 && mdiOrig==o0 && boundEbo==0 && boundIndirect==91);
        mock_ctx=&ctx1;
    }
    mock_ctx=NULL;
    CHECK(logs==1);
    puts("QUADS target-on PASS"); return 0;
}
