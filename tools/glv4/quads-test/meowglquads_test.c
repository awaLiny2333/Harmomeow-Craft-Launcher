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
static int progWarnLogs;
static void OH_LOG_Print(int app,int level,int domain,const char *tag,const char *text, ...) {
    CHECK(app==LOG_APP && (level==LOG_INFO || level==LOG_WARN) && domain==LOG_DOMAIN && tag==LOG_TAG);
    if (level==LOG_INFO && strstr(text,"guard: GLv4 compatibility QUADS enabled")) ++logs;
    if (level==LOG_WARN && strstr(text,"MEOW_GL_QUADS_PROG")) ++progWarnLogs;
}

#ifdef MEOW_PERF_HOOKS
/* 最小 perf 桩：只记录调用、参数与顺序，不做任何 GL 操作；用于验证 QUADS→perf 集成。 */
enum { PERF_CAT_MDI=0, PERF_CAT_FS_STRIP=1, PERF_CAT_QUADS=2, PERF_CAT_OTHER_DRAW=6 };
enum {
    PERF_EV_BEFORE_FS=1, PERF_EV_NOTE_DRAW, PERF_EV_DISPLAY_LIST,
    PERF_EV_GPU_BEGIN, PERF_EV_GPU_END,
    PERF_EV_REAL_DRAW, PERF_EV_REAL_BEGIN, PERF_EV_REAL_END,
    PERF_EV_REAL_CALL_LIST, PERF_EV_REAL_NEW_LIST
};
enum { PERF_LOG_MAX = 256 };
static int perfLog[PERF_LOG_MAX], perfLogCount, perfLogOverflow;
static int perfBeforeFsCalls, perfNoteDrawCalls, perfDisplayListCalls;
static int perfGpuBeginCalls, perfGpuEndCalls, perfLastGpuEnd;
static int perfLastBeforeMode, perfLastBeforeFirst, perfLastBeforeCount;
static int perfLastGpuCat, perfLastGpuCount;
static int perfDrawSawBeforeFs, perfDrawSawNoteDraw, perfBeginSawNoteDraw;
static int perfEndSawNoteDraw, perfCallListSawNoteDraw, perfNewListSawDisplay;
static void perfRecordEvent(int ev) {
    if (perfLogCount < PERF_LOG_MAX) perfLog[perfLogCount++]=ev;
    else ++perfLogOverflow;
}
static int perfIndexOfEvent(int ev,int from) {
    for (int i=from;i<perfLogCount;++i) if (perfLog[i]==ev) return i;
    return -1;
}
static void perfReset(void) {
    perfLogCount=perfLogOverflow=0;
    perfBeforeFsCalls=perfNoteDrawCalls=perfDisplayListCalls=0;
    perfGpuBeginCalls=perfGpuEndCalls=perfLastGpuEnd=0;
    perfLastBeforeMode=perfLastBeforeFirst=perfLastBeforeCount=0;
    perfLastGpuCat=perfLastGpuCount=0;
    perfDrawSawBeforeFs=perfDrawSawNoteDraw=perfBeginSawNoteDraw=-1;
    perfEndSawNoteDraw=perfCallListSawNoteDraw=perfNewListSawDisplay=-1;
}
static void perf_before_fullscreen_draw(unsigned mode,int first,int count) {
    ++perfBeforeFsCalls; perfLastBeforeMode=(int)mode;
    perfLastBeforeFirst=first; perfLastBeforeCount=count;
    perfRecordEvent(PERF_EV_BEFORE_FS);
}
static void perf_note_draw_to_fbo(void) {
    ++perfNoteDrawCalls; perfRecordEvent(PERF_EV_NOTE_DRAW);
}
static void perf_note_display_list(void) {
    ++perfDisplayListCalls; perfRecordEvent(PERF_EV_DISPLAY_LIST);
}
static int perf_gpu_begin_ex(unsigned char cat,unsigned prog,int count) {
    (void)prog;
    ++perfGpuBeginCalls; perfLastGpuCat=(int)cat; perfLastGpuCount=count;
    perfRecordEvent(PERF_EV_GPU_BEGIN);
    return 1;
}
static void perf_gpu_end(int started) {
    ++perfGpuEndCalls; perfLastGpuEnd=started; perfRecordEvent(PERF_EV_GPU_END);
}
static void perf_note_use_program(unsigned prog) { (void)prog; }
static void perf_invalidate_prog_samplers(unsigned prog) { (void)prog; }
static void perf_note_enable(unsigned cap,int on) { (void)cap; (void)on; }
static void perf_note_pop_attrib(void) {}
#endif
#include "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglquads.h"

static int state[65536], polyBack, omit, queries, lastKey, symbolCalls;
/* 仅用于模拟按 GL 规范会被编译进显示列表、编译期不执行的状态命令（如 glUseProgram、
 * glEnable）；glBindBuffer/glBindVertexArray 等绑定命令在 GL_COMPILE 期仍立即执行。 */
static int recordOnly;
static const char *version, *missing;
static unsigned nextBufId = 100, boundEbo, boundArray, boundIndirect, boundCopyWrite, eboFailSize, eboUploads;
static unsigned boundVao, vaoEboMap[64];
static unsigned vaoEboCalls, delVaoCalls;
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
static void useProg(unsigned p) { if (!recordOnly) state[0x8b8d]=(int)p; }
static void bindVao(unsigned v) {
    boundVao=v; boundEbo=v<64 ? vaoEboMap[v] : 0; state[0x8895]=(int)boundEbo;
}
static void vaoEboFn(unsigned vaobj,unsigned buffer) {
    ++vaoEboCalls;
    if (vaobj<64) vaoEboMap[vaobj]=buffer;
    if (vaobj==boundVao) { boundEbo=buffer; state[0x8895]=(int)buffer; }
}
static void delVaosFn(int n,const unsigned *ids) {
    ++delVaoCalls;
    if (n<=0 || !ids) return;
    for (int i=0;i<n;++i) {
        unsigned id=ids[i];
        if (id<64) vaoEboMap[id]=0;
        if (boundVao==id) { boundVao=0; boundEbo=0; state[0x8895]=0; }
    }
}
static void popAttribFn(void) {}
static void enableCap(unsigned c) { if (!recordOnly && c<65536 && state[c]!=-1234) state[c]=1; }
static void disableCap(unsigned c) { if (!recordOnly && c<65536 && state[c]!=-1234) state[c]=0; }

static int orig, multiOrig, converted, expectedFirst, expectedN, expectEbo;
static unsigned expectedMode;
static const void *held16[2], *held32[2];
static void draw(unsigned mode,int first,int n) {
#ifdef MEOW_PERF_HOOKS
    perfDrawSawBeforeFs=perfBeforeFsCalls; perfDrawSawNoteDraw=perfNoteDrawCalls;
    perfRecordEvent(PERF_EV_REAL_DRAW);
#endif
    CHECK(mode==expectedMode && first==expectedFirst && n==expectedN); ++orig;
}
static void multiDraw(unsigned mode,const int *first,const int *count,int drawcount) {
    (void)mode; (void)first; (void)count; (void)drawcount; ++multiOrig;
}
static void other(void) {}
static int drawElemCalls, beginCalls, endCalls;
static int beginSawDirty, beginSawInBegin, endSawDirty, endSawInBegin;
static int newListCalls, endListCalls;
static unsigned lastNewList, lastNewListMode;
#ifdef MEOW_PERF_HOOKS
static int callListCalls;
static unsigned lastCallList;
#endif
static void drawElemMock(unsigned mode,int count,unsigned type,const void *idx) {
    CHECK(mode==4 && count==6 && type==0x1405 && idx==(const void *)0x1234); ++drawElemCalls;
}
static void beginMock(unsigned mode) {
    CHECK(mode==7); ++beginCalls;
    beginSawDirty=quads_draw_dirty; beginSawInBegin=quads_in_begin;
#ifdef MEOW_PERF_HOOKS
    perfBeginSawNoteDraw=perfNoteDrawCalls;
    perfRecordEvent(PERF_EV_REAL_BEGIN);
#endif
}
static void endMock(void) {
    ++endCalls;
    endSawDirty=quads_draw_dirty; endSawInBegin=quads_in_begin;
#ifdef MEOW_PERF_HOOKS
    perfEndSawNoteDraw=perfNoteDrawCalls;
    perfRecordEvent(PERF_EV_REAL_END);
#endif
}
static void newListFn(unsigned list,unsigned mode) {
    ++newListCalls; lastNewList=list; lastNewListMode=mode;
#ifdef MEOW_PERF_HOOKS
    perfNewListSawDisplay=perfDisplayListCalls;
    perfRecordEvent(PERF_EV_REAL_NEW_LIST);
#endif
}
static void endListFn(void) { ++endListCalls; }
#ifdef MEOW_PERF_HOOKS
static void callListFn(unsigned list) {
    ++callListCalls; lastCallList=list;
    perfCallListSawNoteDraw=perfNoteDrawCalls;
    perfRecordEvent(PERF_EV_REAL_CALL_LIST);
}
#endif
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
    recordOnly=0; vaoEboCalls=0; delVaoCalls=0;
    newListCalls=0; endListCalls=0; lastNewList=0; lastNewListMode=0;
#ifdef MEOW_PERF_HOOKS
    callListCalls=0; lastCallList=0;
#endif
    beginCalls=0; endCalls=0; drawElemCalls=0;
    beginSawDirty=beginSawInBegin=endSawDirty=endSawInBegin=0;
#ifdef MEOW_PERF_HOOKS
    perfReset();
#endif
    config("MEOW_GL_QUADS",sw); config("MEOWCRAFT_RENDERER",renderer); config("MEOWCRAFT_GL_PROFILE",profile);
    orig=converted=queries=logs=progWarnLogs=0;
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
    /* 清掉宿主可能预设的调优开关，确保默认值与 WARN 断言可复现。 */
    config("MEOW_GL_QUADS_PROG",NULL);
    config("MEOW_GL_QUADS_STATS",NULL);
    if (!strcmp(argv[1],"off")) {
        CHECK(!MEOW_QUADS_TARGET); start("1",0);
        CHECK(!quads_active()); CHECK(!quads_take_draw_dirty());
        call(7,0,4,0); CHECK(!queries && !symbolCalls);
#ifdef MEOW_PERF_HOOKS
        /* QUADS 关闭时不得触发任何 perf 钩子。 */
        CHECK(!perfBeforeFsCalls && !perfNoteDrawCalls && !perfGpuBeginCalls && !perfDisplayListCalls);
#endif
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
    CHECK(quads_allow_prog_draw == 0); /* 单次 prog!=0 默认关闭 */
    CHECK(progWarnLogs==0);
    /* quads_init 先复位为 0；单次 program 绘制转换只接受显式 "1"，
     * 未设/空/"0" 静默关闭，其余非空值关闭并打 WARN。 */
    quads_allow_prog_draw=1; start("1",1); CHECK(quads_allow_prog_draw==0);
    config("MEOW_GL_QUADS_PROG","1"); start("1",1);
    CHECK(quads_allow_prog_draw==1 && progWarnLogs==0);
    static const char *const prog_off[]={"0", "", "true", "01", " 1", "1 ", "1.0", "yes"};
    for (unsigned i=0;i<sizeof prog_off/sizeof prog_off[0];++i) {
        config("MEOW_GL_QUADS_PROG",prog_off[i]);
        start("1",1);
        CHECK(quads_allow_prog_draw==0);
        /* start 会重置计数：无效非空值恰好打一条 WARN，空/"0" 不打。 */
        CHECK(progWarnLogs == (prog_off[i][0]!='\0' && strcmp(prog_off[i],"0")!=0));
    }
    /* QUADS 未启用时不解析 PROG，也不打 PROG WARN；quads_init 仍会复位旧值。 */
    quads_allow_prog_draw=1;
    config("MEOW_GL_QUADS_PROG","true"); start("0",0);
    CHECK(quads_allow_prog_draw==0 && progWarnLogs==0);
    config("MEOW_GL_QUADS_PROG",NULL); start("1",1);
    CHECK(quads_allow_prog_draw==0);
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
    /* Begin 前先登记 draw_dirty；Begin/End 不修改同步查询状态（不置 dirty_mask）。 */
    quads_tls.dirty_mask=0;
    hBegin(7);
    CHECK(beginCalls==1 && beginSawDirty==1 && beginSawInBegin==1 && quads_in_begin==1);
    CHECK(quads_take_draw_dirty());
    CHECK(quads_tls.dirty_mask==0);
    hEnd();
    CHECK(beginCalls==1 && endCalls==1 && endSawDirty==0 && endSawInBegin==1);
    CHECK(!quads_take_draw_dirty() && quads_in_begin==0 && quads_tls.dirty_mask==0);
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
    /* 默认关闭：prog!=0 单绘制回退；显式开启后才转换。 */
    CHECK(quads_allow_prog_draw==0);
    { int saved=state[0x8b8d]; state[0x8b8d]=11;
      call(7,0,4,0);
      quads_allow_prog_draw=1; call(7,0,4,1);
      quads_allow_prog_draw=0; state[0x8b8d]=saved; }
    /* O2 为显式 opt-in：本段单独打开；测试默认值已在上面断言为 0。 */
    quads_allow_prog_draw=1;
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

    /* ---- 评审修复回归：VAO 缓存生命周期、上下文镜像、显示列表与绘制脏位 ---- */
    start("1",1);
    QuadsDeleteFn hDelVao=(QuadsDeleteFn)quads_wrap("glDeleteVertexArrays",(GlProc)delVaosFn);
    QuadsUInt2Fn hVaoEbo=(QuadsUInt2Fn)quads_wrap("glVertexArrayElementBuffer",(GlProc)vaoEboFn);
    QuadsUInt2Fn hNewList=(QuadsUInt2Fn)quads_wrap("glNewList",(GlProc)newListFn);
    QuadsVoidFn hEndList=(QuadsVoidFn)quads_wrap("glEndList",(GlProc)endListFn);
    CHECK(hDelVao==(QuadsDeleteFn)quads_hook_delete_vaos);
    CHECK(hVaoEbo==(QuadsUInt2Fn)quads_hook_vao_ebo);
    CHECK(hNewList==(QuadsUInt2Fn)quads_hook_new_list && hEndList==(QuadsVoidFn)quads_hook_end_list);

    /* (b) glDeleteVertexArrays 清空整张 VAO->EBO 缓存；空删除不得改动缓存；
     * 删除期间未被镜像的 EBO 变化不得被陈旧 0 命中（探针 A）。 */
    {
        start("1",1);
        int c1=11;
        mock_ctx=&c1;
        state[0x8b8d]=0; state[0x8895]=0;
        expectEbo=1;
        call(7,0,16,1);                 /* 建立 c->ctx；首绘时 cur_vao 未知 */
        hBindVao(0);
        call(7,0,16,1);                 /* 同步并缓存 vao0->EBO 0 */
        CHECK(quads_tls.ctx==&c1 && quads_tls.cur_vao_known && quads_tls.cur_vao==0);
        CHECK(quads_tls.vao_ebo[0].valid && quads_tls.vao_ebo[0].vao==0 && quads_tls.vao_ebo[0].ebo==0);
        hVaoEbo(5,77);                  /* 其他槽位同样应随删除 VAO 失效 */
        CHECK(quads_tls.vao_ebo[5].valid && quads_tls.vao_ebo[5].vao==5 && quads_tls.vao_ebo[5].ebo==77);
        CHECK(quads_tls.dirty_mask==0);
        unsigned char dm=quads_tls.dirty_mask;
        hDelVao(0,NULL);                /* 合法空操作：不清缓存/当前 VAO/不置脏 */
        hDelVao(3,NULL);
        { unsigned dummy=12; hDelVao(0,&dummy); }
        CHECK(delVaoCalls==3);
        CHECK(quads_tls.cur_vao_known && quads_tls.cur_vao==0);
        CHECK(quads_tls.vao_ebo[0].valid && quads_tls.vao_ebo[5].valid);
        CHECK(quads_tls.dirty_mask==dm);
        unsigned del9=9;
        hDelVao(1,&del9);
        CHECK(delVaoCalls==4);
        CHECK(!quads_tls.cur_vao_known);
        CHECK(!quads_tls.vao_ebo[0].valid && !quads_tls.vao_ebo[5].valid);
        CHECK((quads_tls.dirty_mask & QUADS_DIRTY_EBO)!=0);
        hBind(0x8893,42);               /* 真实 VAO0 的 EBO 变为 42，此时 cur_vao 未知 */
        CHECK(!quads_tls.cur_vao_known && !quads_tls.vao_ebo[0].valid);
        hBindVao(0);                    /* 重绑同名 VAO：必须未命中并重查，不能信旧 0 */
        CHECK(quads_tls.cur_vao_known && quads_tls.cur_vao==0);
        CHECK((quads_tls.dirty_mask & QUADS_DIRTY_EBO)!=0);
        int o=orig,c=converted,q=queries;
        expectedMode=7; expectedFirst=0; expectedN=16;
        entry(7,0,16);                  /* 实际 EBO=42 -> 必须回退原调用且不动 EBO */
        CHECK(orig==o+1 && converted==c && queries>q);
        CHECK(boundEbo==42 && state[0x8895]==42);
    }

    /* (c) 删除 buffer 时，非当前 VAO 的缓存条目必须失效而不是写 0（探针 B）。 */
    {
        start("1",1);
        int c1=21;
        mock_ctx=&c1;
        state[0x8b8d]=0; state[0x8895]=0;
        expectEbo=1;
        call(7,0,16,1);
        hBindVao(0);
        call(7,0,16,1);                 /* 缓存 vao0->0 */
        hBindVao(3);
        hBind(0x8893,77);               /* VAO3 附着 EBO 77；缓存 vao3->77 */
        CHECK(quads_tls.vao_ebo[3].valid && quads_tls.vao_ebo[3].vao==3 && quads_tls.vao_ebo[3].ebo==77);
        hVaoEbo(4,77);                  /* 另一非当前 VAO 也缓存 77 */
        CHECK(vaoEboCalls==1);
        CHECK(quads_tls.vao_ebo[4].valid && quads_tls.vao_ebo[4].vao==4 && quads_tls.vao_ebo[4].ebo==77);
        hBindVao(0);                    /* 切回 VAO0：命中 vao0->0 */
        CHECK(quads_tls.cur_vao==0 && quads_tls.ebo_zero==1);
        CHECK(boundVao==0 && boundEbo==0 && state[0x8895]==0);
        unsigned dead77=77;
        hDel(1,&dead77);
        CHECK(!quads_tls.vao_ebo[3].valid && !quads_tls.vao_ebo[4].valid);
        CHECK(quads_tls.vao_ebo[0].valid && quads_tls.vao_ebo[0].ebo==0);
        CHECK(boundEbo==0 && state[0x8895]==0);
        hBindVao(3);                    /* 重绑 VAO3：实际 EBO=77，必须重查并回退 */
        CHECK(quads_tls.cur_vao==3 && boundVao==3 && boundEbo==77 && state[0x8895]==77);
        int o=orig,c=converted,q=queries;
        expectedMode=7; expectedFirst=0; expectedN=16;
        entry(7,0,16);
        CHECK(orig==o+1 && converted==c && queries>q);
        CHECK(boundEbo==77 && state[0x8895]==77);
    }

    /* (d) 别的 context 上的状态钩子不得改写本 context 缓存/清脏位；切回后必须重查（探针 E）。 */
    {
        start("1",1);
        int c1=31,c2=32;
        mock_ctx=&c1;
        state[0x8b8d]=5; state[0x8895]=0;
        expectEbo=0;
        call(7,0,16,0);                 /* 首次同步：c->ctx=c1，cur_prog=5，回退 */
        hBindVao(0);
        hVaoEbo(7,33);
        hBind(0x8893,0);                /* 同步 vao0->0，清 EBO 脏位 */
        CHECK(quads_tls.ctx==&c1 && quads_tls.cur_prog==5 && quads_tls.cur_vao==0);
        CHECK(quads_tls.cur_vao_known && quads_tls.ebo_zero==1 && quads_tls.dirty_mask==0);
        CHECK(quads_tls.vao_ebo[0].valid && quads_tls.vao_ebo[0].ebo==0);
        CHECK(quads_tls.vao_ebo[7].valid && quads_tls.vao_ebo[7].vao==7 && quads_tls.vao_ebo[7].ebo==33);
        mock_ctx=&c2;
        hUse(0);                        /* ctx2 的 program=0 不得覆盖 ctx1 的 cur_prog=5 */
        CHECK(quads_tls.cur_prog==5 && (quads_tls.dirty_mask & QUADS_DIRTY_PROG)!=0);
        CHECK(state[0x8b8d]==0);        /* 真实调用照常透传 */
        hBind(0x8893,42);               /* ctx2 的 EBO=42 不得覆盖 ctx1 缓存/ebo_zero */
        CHECK(quads_tls.ebo_zero==1 && quads_tls.cur_vao==0 && quads_tls.cur_vao_known);
        CHECK(quads_tls.vao_ebo[0].valid && quads_tls.vao_ebo[0].ebo==0);
        CHECK((quads_tls.dirty_mask & QUADS_DIRTY_EBO)!=0);
        hBindVao(5);
        CHECK(quads_tls.cur_vao==0 && quads_tls.cur_vao_known);
        CHECK(!quads_tls.vao_ebo[5].valid && (quads_tls.dirty_mask & QUADS_DIRTY_EBO)!=0);
        hVaoEbo(7,0);
        CHECK(quads_tls.vao_ebo[7].valid && quads_tls.vao_ebo[7].ebo==33);
        CHECK((quads_tls.dirty_mask & QUADS_DIRTY_EBO)!=0);
        hVaoEbo(0,99);
        CHECK(quads_tls.vao_ebo[0].valid && quads_tls.vao_ebo[0].ebo==0);
        CHECK((quads_tls.dirty_mask & QUADS_DIRTY_EBO)!=0);
        /* 回到 ctx1：恢复 ctx1 的真实状态；脏位必须迫使重查并回退。 */
        mock_ctx=&c1;
        state[0x8b8d]=5; state[0x8895]=0; boundVao=0; boundEbo=0; vaoEboMap[0]=0;
        int o=orig,c=converted,q=queries;
        expectedMode=7; expectedFirst=0; expectedN=16;
        entry(7,0,16);
        CHECK(orig==o+1 && converted==c && queries>q);
        CHECK(quads_tls.cur_prog==5 && quads_tls.ebo_zero==1);
        CHECK(boundEbo==0 && state[0x8895]==0);
    }

    /* 尚无当前 context（缓存未建立）时，钩子同样只置脏、不写缓存。 */
    {
        start("1",1);
        mock_ctx=NULL;
        state[0x8b8d]=5; state[0x8895]=0;
        hUse(5);
        hBind(0x8893,42);
        hBindVao(3);
        hVaoEbo(1,7);
        CHECK(quads_tls.ctx==NULL && !quads_tls.cur_vao_known);
        CHECK(!quads_tls.vao_ebo[0].valid && !quads_tls.vao_ebo[1].valid && !quads_tls.vao_ebo[3].valid);
        CHECK((quads_tls.dirty_mask & (QUADS_DIRTY_PROG|QUADS_DIRTY_EBO)) ==
              (QUADS_DIRTY_PROG|QUADS_DIRTY_EBO));
    }

    /* (e) GL_COMPILE：按规范只有状态命令被编译；glEndList 必须全量重查并清空 VAO/MDI 缓存。 */
    {
        /* 1) 编译 glEnable(GL_PRIMITIVE_RESTART) + glUseProgram 不改变实际状态；
         *    实际 VAO1/EBO42；EndList 后首绘重查并回退，EBO 保持 42。 */
        start("1",1);
        int c1=41;
        mock_ctx=&c1;
        state[0x8b8d]=0; state[0x8895]=0; state[0x8f9d]=0;
        expectEbo=1;
        call(7,0,16,1);
        hBindVao(1);
        call(7,0,16,1);
        hBind(0x8893,42);               /* 实际 VAO1 的 EBO=42 */
        CHECK(quads_tls.cur_vao==1 && quads_tls.cur_vao_known);
        CHECK(quads_tls.vao_ebo[1].valid && quads_tls.vao_ebo[1].vao==1 && quads_tls.vao_ebo[1].ebo==42);
        CHECK(quads_tls.ebo_zero==0 && quads_tls.dirty_mask==0 && boundEbo==42 && state[0x8895]==42);
        hNewList(5,0x1300);             /* GL_COMPILE */
        CHECK(newListCalls==1 && lastNewList==5 && lastNewListMode==0x1300);
        CHECK(quads_compiling_list==1);
        CHECK((quads_tls.dirty_mask & QUADS_DIRTY_LIST_RM)!=0);
        recordOnly=1;                   /* 仅 gate 被编译的状态命令；bind 立即执行 */
        hEn(0x8F9D);                    /* glEnable(GL_PRIMITIVE_RESTART) 被编译 */
        hUse(0);                        /* glUseProgram 被编译 */
        recordOnly=0;
        CHECK(state[0x8b8d]==0 && state[0x8f9d]==0);
        CHECK(boundVao==1 && boundEbo==42 && state[0x8895]==42);
        quads_mdi.shadow_valid=1; quads_mdi.elem_cache_valid=1;
        hEndList();
        CHECK(endListCalls==1 && quads_compiling_list==0);
        CHECK(quads_tls.dirty_mask==QUADS_DIRTY_ALL);
        CHECK(!quads_tls.cur_vao_known);
        CHECK(!quads_tls.vao_ebo[0].valid && !quads_tls.vao_ebo[1].valid && !quads_tls.vao_ebo[2].valid);
        CHECK(!quads_mdi.shadow_valid && !quads_mdi.elem_cache_valid);
        int o=orig,c=converted,q=queries;
        expectedMode=7; expectedFirst=0; expectedN=16;
        entry(7,0,16);
        CHECK(orig==o+1 && converted==c && queries>q);
        CHECK(quads_tls.cur_prog==0 && quads_tls.ebo_zero==0 && quads_tls.dirty_mask==0);
        CHECK(boundEbo==42 && state[0x8895]==42);

        /* 2) 规范更正：glBindVertexArray/glBindBuffer 在 GL_COMPILE 期也立即执行，
         *    不得按编译状态延迟/gate；EndList 仍清空缓存并强制重查。 */
        start("1",1);
        int c2=42;
        mock_ctx=&c2;
        state[0x8b8d]=0; state[0x8895]=0;
        expectEbo=1;
        call(7,0,16,1);
        hBindVao(1);
        call(7,0,16,1);
        hBind(0x8893,42);
        CHECK(boundVao==1 && boundEbo==42 && quads_tls.vao_ebo[1].valid && quads_tls.vao_ebo[1].ebo==42);
        hNewList(12,0x1300);
        CHECK(quads_compiling_list==1);
        hBindVao(2);                    /* GL_COMPILE 期立即执行：切到 VAO2 */
        hBind(0x8893,0);                /* 立即执行：VAO2 EBO=0 */
        CHECK(quads_compiling_list==1);
        CHECK(boundVao==2 && boundEbo==0 && state[0x8895]==0);
        CHECK(quads_tls.cur_vao==2 && quads_tls.cur_vao_known);
        CHECK(quads_tls.vao_ebo[2].valid && quads_tls.vao_ebo[2].vao==2 && quads_tls.vao_ebo[2].ebo==0);
        quads_mdi.shadow_valid=1; quads_mdi.elem_cache_valid=1;
        hEndList();
        CHECK(quads_compiling_list==0 && quads_tls.dirty_mask==QUADS_DIRTY_ALL);
        CHECK(!quads_tls.cur_vao_known && !quads_tls.vao_ebo[2].valid);
        CHECK(!quads_mdi.shadow_valid && !quads_mdi.elem_cache_valid);
        q=queries;
        call(7,0,16,1);                 /* 实际 VAO2/EBO0：重查后转换 */
        CHECK(queries>q);
        CHECK(quads_tls.cur_prog==0 && quads_tls.ebo_zero==1 && quads_tls.dirty_mask==0);
        CHECK(boundEbo==0 && state[0x8895]==0);

        /* 3) GL_COMPILE_AND_EXECUTE / list 0 不置编译标志，但 EndList 仍全量作废。 */
        quads_tls.dirty_mask=0;
        quads_tls.cur_vao_known=1;
        quads_tls.vao_ebo[6].valid=1; quads_tls.vao_ebo[6].vao=6; quads_tls.vao_ebo[6].ebo=55;
        hNewList(11,0x1301);
        CHECK(quads_compiling_list==0);
        hEndList();
        CHECK(quads_compiling_list==0 && quads_tls.dirty_mask==QUADS_DIRTY_ALL);
        CHECK(!quads_tls.cur_vao_known && !quads_tls.vao_ebo[6].valid);
        hNewList(0,0x1300);
        CHECK(quads_compiling_list==0);
        hEndList();

        /* 4) PROG：实际 program=5、allow=1 下首绘转换；列表编译 glUseProgram(0) 后
         *    EndList 必须重新查询 PROG；关闭 allow 后首绘须回退。 */
        start("1",1);
        int c3=43;
        mock_ctx=&c3;
        quads_allow_prog_draw=1;
        state[0x8b8d]=5; state[0x8895]=0;
        expectEbo=1;
        call(7,0,16,1);
        CHECK(quads_tls.cur_prog==5 && quads_tls.dirty_mask==0);
        hNewList(6,0x1300);
        CHECK(quads_compiling_list==1);
        recordOnly=1; hUse(0); recordOnly=0;
        CHECK(state[0x8b8d]==5);        /* 编译期 glUseProgram 未改变实际 program */
        hEndList();
        CHECK(quads_compiling_list==0 && quads_tls.dirty_mask==QUADS_DIRTY_ALL);
        quads_allow_prog_draw=0;
        o=orig; c=converted; q=queries;
        expectedMode=7; expectedFirst=0; expectedN=16;
        entry(7,0,16);
        CHECK(orig==o+1 && converted==c && queries>q);
        CHECK(quads_tls.cur_prog==5 && quads_tls.dirty_mask==0);
        CHECK(boundEbo==0 && state[0x8895]==0);
    }

#ifdef MEOW_PERF_HOOKS
    /* ---- perf 钩子集成回归（仅 -DMEOW_PERF_HOOKS 构建运行；桩不执行 GL）---- */
    {
        start("1",1);
        QuadsUIntFn hCallList=(QuadsUIntFn)quads_wrap("glCallList",(GlProc)callListFn);
        CHECK(hCallList==(QuadsUIntFn)quads_hook_call_list);

        /* 1) quads_draw：perf_before_fullscreen_draw 必须先于 perf_note_draw_to_fbo。 */
        int ctxP=51;
        mock_ctx=&ctxP;
        state[0x8b8d]=0; state[0x8895]=42; /* 非零 EBO -> 回退路径 */
        expectEbo=0;
        perfReset();
        expectedMode=7; expectedFirst=0; expectedN=16;
        entry(7,0,16);
        CHECK(perfBeforeFsCalls==1 && perfNoteDrawCalls==1);
        CHECK(perfLastBeforeMode==7 && perfLastBeforeFirst==0 && perfLastBeforeCount==16);
        int iBefore=perfIndexOfEvent(PERF_EV_BEFORE_FS,0);
        int iNote=perfIndexOfEvent(PERF_EV_NOTE_DRAW,0);
        int iBegin=perfIndexOfEvent(PERF_EV_GPU_BEGIN,0);
        int iReal=perfIndexOfEvent(PERF_EV_REAL_DRAW,0);
        int iEnd=perfIndexOfEvent(PERF_EV_GPU_END,0);
        CHECK(iBefore==0 && iNote==1 && iBegin==2 && iReal==3 && iEnd==4);
        CHECK(perfDrawSawBeforeFs==1 && perfDrawSawNoteDraw==1);
        CHECK(perfGpuBeginCalls==1 && perfGpuEndCalls==1 && perfLastGpuEnd==1);
        CHECK(perfLastGpuCat==PERF_CAT_OTHER_DRAW && perfLastGpuCount==16);
        CHECK(!perfLogOverflow);

        /* 2) Begin 先于真实 glBegin 调 perf；Begin 内 glCallList/glEnd 不调 perf；
         *    Begin 外的 glCallList 与裸 quads_note_draw 仍正常触发。 */
        start("1",1);
        perfReset();
        hBegin(7);
        CHECK(perfNoteDrawCalls==1 && perfBeforeFsCalls==0 && perfBeginSawNoteDraw==1);
        CHECK(perfLogCount==2 && perfLog[0]==PERF_EV_NOTE_DRAW && perfLog[1]==PERF_EV_REAL_BEGIN);
        CHECK(quads_in_begin==1);
        hCallList(5);
        CHECK(perfNoteDrawCalls==1 && perfCallListSawNoteDraw==1 && callListCalls==1 && lastCallList==5);
        CHECK(perfLogCount==3 && perfLog[2]==PERF_EV_REAL_CALL_LIST);
        quads_note_draw();              /* Begin 内直接 note 也必须跳过 perf */
        CHECK(perfNoteDrawCalls==1);
        hEnd();
        CHECK(perfNoteDrawCalls==1 && perfEndSawNoteDraw==1);
        CHECK(perfLogCount==4 && perfLog[3]==PERF_EV_REAL_END && quads_in_begin==0);
        perfReset();
        hCallList(6);
        CHECK(perfNoteDrawCalls==1 && perfCallListSawNoteDraw==1 && callListCalls==2 && lastCallList==6);
        CHECK(perfBeforeFsCalls==0 && perfLogCount==2 &&
              perfLog[0]==PERF_EV_NOTE_DRAW && perfLog[1]==PERF_EV_REAL_CALL_LIST);
        perfReset();
        quads_note_draw();
        CHECK(perfNoteDrawCalls==1 && quads_take_draw_dirty());
        CHECK(perfLogCount==1 && perfLog[0]==PERF_EV_NOTE_DRAW);

        /* 3) GL_COMPILE：quads_note_draw/glCallList 均跳过 perf；EndList 不补发 perf。 */
        start("1",1);
        perfReset();
        hNewList(7,0x1300);
        CHECK(quads_compiling_list==1 && perfDisplayListCalls==1 && perfNewListSawDisplay==1);
        CHECK(perfLogCount==2 && perfLog[0]==PERF_EV_DISPLAY_LIST && perfLog[1]==PERF_EV_REAL_NEW_LIST);
        perfReset();
        quads_note_draw();              /* 编译期直接 note 也必须跳过 perf */
        CHECK(perfNoteDrawCalls==0);
        hBegin(7);                      /* GL_COMPILE 内 glBegin 也不得触发 perf */
        CHECK(perfNoteDrawCalls==0 && perfBeginSawNoteDraw==0 && quads_in_begin==1);
        hEnd();
        CHECK(perfNoteDrawCalls==0 && perfEndSawNoteDraw==0 && quads_in_begin==0);
        hCallList(8);
        CHECK(perfNoteDrawCalls==0 && perfCallListSawNoteDraw==0 && callListCalls==1 && lastCallList==8);
        CHECK(perfLogCount==3 && perfLog[0]==PERF_EV_REAL_BEGIN &&
              perfLog[1]==PERF_EV_REAL_END && perfLog[2]==PERF_EV_REAL_CALL_LIST);
        hEndList();
        CHECK(quads_compiling_list==0 && perfNoteDrawCalls==0 && perfDisplayListCalls==0);
        CHECK(perfLogCount==3);

        /* 4) glNewList 对任何非零 list 都在真实 glNewList 前调 perf_note_display_list；
         *    GL_COMPILE 与 GL_COMPILE_AND_EXECUTE 均覆盖，list==0 不调用。 */
        start("1",1);
        perfReset();
        hNewList(9,0x1301);
        CHECK(quads_compiling_list==0 && perfDisplayListCalls==1 && perfNewListSawDisplay==1);
        CHECK(perfLogCount==2 && perfLog[0]==PERF_EV_DISPLAY_LIST && perfLog[1]==PERF_EV_REAL_NEW_LIST);
        hEndList();
        CHECK(perfDisplayListCalls==1);
        start("1",1);
        perfReset();
        hNewList(0,0x1300);
        CHECK(perfDisplayListCalls==0 && perfNewListSawDisplay==0 && quads_compiling_list==0);
        CHECK(perfLogCount==1 && perfLog[0]==PERF_EV_REAL_NEW_LIST);
        hEndList();
        CHECK(perfDisplayListCalls==0 && endListCalls==1);
        CHECK(!perfLogOverflow);
    }
#endif

    mock_ctx=NULL;
    CHECK(logs==1);
#ifdef MEOW_PERF_HOOKS
    puts("QUADS target-on perf PASS"); return 0;
#else
    puts("QUADS target-on PASS"); return 0;
#endif
}
