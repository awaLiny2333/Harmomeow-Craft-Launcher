/* 直接编译生产 shim，用假的 Vulkan loader 验证布局记录；不连接 GPU 或设备。 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail_calloc, fail_realloc;
static void* test_calloc(size_t n, size_t size) {
    if (fail_calloc) { fail_calloc = 0; return NULL; }
    return calloc(n, size);
}
static void* test_realloc(void* p, size_t size) {
    if (fail_realloc) { fail_realloc = 0; return NULL; }
    return realloc(p, size);
}
#define calloc test_calloc
#define realloc test_realloc
#ifndef MEOW_VK_SOURCE
#define MEOW_VK_SOURCE "../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowvulkan.c"
#endif
#include MEOW_VK_SOURCE
#undef calloc
#undef realloc

/* 白盒检查只读句柄，实际 push 回归走生产分配、更新与绑定入口。 */
#ifndef MEOW_TEST_LEGACY_LAYOUT
static VkDescriptorSetLayout meow_f72_lookup_dsl(void* layout, uint32_t set) {
    MeowF72SetLayout* entry = meow_f72_lookup_set(layout, set);
    return entry ? entry->orig : VK_NULL_HANDLE;
}
static VkDescriptorSetLayout meow_f72_mirror_of(VkDescriptorSetLayout dsl) {
    MeowF72DslSlot* s = meow_f72_dsl_find((uintptr_t)dsl);
    return s ? s->mirror : VK_NULL_HANDLE;
}
#endif

static uintptr_t next_pipeline = 0x10000, next_dsl = 0x20000;
static unsigned destroyed_pipeline, destroyed_dsl;
static const void* last_allocator;
static int unavailable_swapchain;
static void fake_other(void) {}
static int fake_create_pipeline(void* dev, const void* ci, const void* allocator, void** out) {
    (void)dev; (void)ci; (void)allocator;
    *out = (void*)next_pipeline++;
    return VK_SUCCESS;
}
static int fake_create_dsl(void* dev, const void* ci, const void* allocator, void** out) {
    (void)dev; (void)ci; (void)allocator;
    static uintptr_t next_mirror = 0x90000;
    *out = allocator == NULL && ((const VkDescriptorSetLayoutCreateInfo*)ci)->flags == 0
        ? (void*)next_mirror++ : (void*)next_dsl++;
    return VK_SUCCESS;
}
static void fake_destroy_pipeline(VkDevice dev, VkPipelineLayout layout, const VkAllocationCallbacks* allocator) {
    (void)dev; (void)layout;
    last_allocator = allocator;
    ++destroyed_pipeline;
}
static void fake_destroy_dsl(VkDevice dev, VkDescriptorSetLayout layout, const VkAllocationCallbacks* allocator) {
    (void)dev; (void)layout;
    last_allocator = allocator;
    ++destroyed_dsl;
}
static VkDescriptorSetLayout allocated_from;
static int fake_alloc_sets(void* dev, const void* ci, void** out) {
    const VkDescriptorSetAllocateInfo* ai = ci;
    allocated_from = ai->pSetLayouts[0];
    *out = (void*)0x456;
    return VK_SUCCESS;
}
static void fake_update(void* dev, uint32_t n, const void* w, uint32_t copies, const void* c) {
    assert(n == 1 && ((const VkWriteDescriptorSet*)w)->dstSet == (VkDescriptorSet)0x456);
}
static void fake_bind(void* cmd, uint32_t bp, void* layout, uint32_t first, uint32_t n,
                      const void* sets, uint32_t offsets, const void* dyn) {
    assert(n == 1 && *(const VkDescriptorSet*)sets == (VkDescriptorSet)0x456);
}
static uintptr_t next_fence = 1;
static unsigned destroyed_fences, native_waits, idle_calls, wait_count, wait_all;
static int wait_rc = VK_TIMEOUT, submit_rc, status_rc = VK_NOT_READY;
static unsigned submit_calls, native_count, reset_mask;
static int fake_reset_pool(void* dev, void* pool, uint32_t flags) {
    reset_mask |= (unsigned)(uintptr_t)pool;
    return VK_SUCCESS;
}
static int fake_create_sem(void* dev, const void* ci, const void* a, void** out) {
    *out = (void*)12;
    return VK_SUCCESS;
}
static int fake_create_fence(void* dev, const void* ci, const void* a, void** out) {
    *out = (void*)next_fence++;
    return VK_SUCCESS;
}
static void fake_destroy_fence(void* dev, uint64_t fence, const void* a) {
    assert(fence != 0);
    ++destroyed_fences;
}
static int fake_submit(void* q, uint32_t n, const void* infos, uint64_t fence) {
    ++submit_calls;
    assert(n == 1 && fence && ((const VkSubmitInfo*)infos)->signalSemaphoreCount == 0);
    return submit_rc;
}
static int fake_fence_status(void* dev, uint64_t fence) { return status_rc; }
static int fake_wait_fences(void* dev, uint32_t n, const uint64_t* ff, uint32_t all, uint64_t ns) {
    wait_count = n; wait_all = all;
    return wait_rc;
}
static int fake_idle(void* queue) { ++idle_calls; return VK_SUCCESS; }
static int fake_wait_native(void* dev, const void* info, uint64_t ns) {
    ++native_waits;
    native_count = ((const VkSemaphoreWaitInfo*)info)->semaphoreCount;
    return VK_TIMEOUT;
}
static int fake_counter(void* dev, uint64_t sem, uint64_t* value) { *value = 0; return VK_SUCCESS; }
static PFN_vkVoidFunctionLocal fake_gdpa(VkDevice dev, const char* name) {
    if (!strcmp(name, "vkCreateSemaphore")) return (PFN_vkVoidFunctionLocal)fake_create_sem;
    if (!strcmp(name, "vkResetDescriptorPool")) return (PFN_vkVoidFunctionLocal)fake_reset_pool;
    if (!strcmp(name, "vkAllocateDescriptorSets")) return (PFN_vkVoidFunctionLocal)fake_alloc_sets;
    if (!strcmp(name, "vkUpdateDescriptorSets")) return (PFN_vkVoidFunctionLocal)fake_update;
    if (!strcmp(name, "vkCmdBindDescriptorSets")) return (PFN_vkVoidFunctionLocal)fake_bind;
    if (!strcmp(name, "vkCreateFence")) return (PFN_vkVoidFunctionLocal)fake_create_fence;
    if (!strcmp(name, "vkDestroyFence")) return (PFN_vkVoidFunctionLocal)fake_destroy_fence;
    if (!strcmp(name, "vkQueueSubmit")) return (PFN_vkVoidFunctionLocal)fake_submit;
    if (!strcmp(name, "vkGetFenceStatus")) return (PFN_vkVoidFunctionLocal)fake_fence_status;
    if (!strcmp(name, "vkWaitForFences")) return (PFN_vkVoidFunctionLocal)fake_wait_fences;
    if (!strcmp(name, "vkQueueWaitIdle")) return (PFN_vkVoidFunctionLocal)fake_idle;
    if (!strcmp(name, "vkWaitSemaphores")) return (PFN_vkVoidFunctionLocal)fake_wait_native;
    if (!strcmp(name, "vkGetSemaphoreCounterValue")) return (PFN_vkVoidFunctionLocal)fake_counter;
    (void)dev;
    if (!strcmp(name, "vkCreatePipelineLayout")) return (PFN_vkVoidFunctionLocal)fake_create_pipeline;
    if (!strcmp(name, "vkDestroyPipelineLayout")) return (PFN_vkVoidFunctionLocal)fake_destroy_pipeline;
    if (!strcmp(name, "vkCreateDescriptorSetLayout")) return (PFN_vkVoidFunctionLocal)fake_create_dsl;
    if (!strcmp(name, "vkDestroyDescriptorSetLayout")) return (PFN_vkVoidFunctionLocal)fake_destroy_dsl;
    return fake_other;
}
static VkResult fake_create_device(VkPhysicalDevice pdev, const VkDeviceCI* ci,
                                   const void* allocator, VkDevice* out) {
    (void)pdev; (void)ci; (void)allocator;
    *out = (VkDevice)1;
    return VK_SUCCESS;
}
static PFN_vkVoidFunctionLocal fake_gipa(VkInstance inst, const char* name) {
    (void)inst;
    if (unavailable_swapchain && (!strcmp(name, "vkCreateSwapchainKHR") || !strcmp(name, "vkCreateSwapchain"))) return NULL;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunctionLocal)fake_gdpa;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunctionLocal)fake_create_device;
    return fake_gdpa((VkDevice)1, name);
}
static void reset_state(void) {
    meow_f72_shutdown();
    destroyed_pipeline = destroyed_dsl = 0;
    next_pipeline = 0x10000; next_dsl = 0x20000;
    fail_calloc = fail_realloc = 0;
    unavailable_swapchain = 0;
    g_real = (void*)1; /* 让 init_once 不打开真正的 /system loader。 */
    g_hooks = 1;
    g_gipa = fake_gipa; g_gdpa = fake_gdpa;
    g_dev_seen = (VkDevice)1;
    g_inst_seen = (VkInstance)2;
}
static void* create_pipeline(VkDescriptorSetLayout dsl) {
    VkPipelineLayoutCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = 1; ci.pSetLayouts = &dsl;
    void* out = NULL;
    assert(log_vkCreatePipelineLayout((void*)1, &ci, NULL, &out) == VK_SUCCESS);
    return out;
}
static void* create_dsl(int push) {
    VkDescriptorSetLayoutBinding b = {0};
    b.binding = 0; b.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b.descriptorCount = 1; b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.flags = push ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0;
    ci.bindingCount = 1; ci.pBindings = &b;
    void* out = NULL;
    assert(log_vkCreateDescriptorSetLayout((void*)1, &ci, NULL, &out) == VK_SUCCESS);
    return out;
}
static void test_lookup_paths(void) {
    reset_state();
    const char* names[] = {
        "vkCreatePipelineLayout", "vkDestroyPipelineLayout", "vkCreateDescriptorSetLayout",
        "vkDestroyDescriptorSetLayout", "vkCreateSemaphore", "vkDestroySemaphore",
        "vkWaitSemaphores", "vkWaitSemaphoresKHR", "vkGetSemaphoreCounterValueKHR",
        "vkQueueSubmit", "vkQueueSubmit2KHR", "vkCmdPushDescriptorSetKHR",
        "vkCmdPushDescriptorSetWithTemplateKHR", "vkCreateDescriptorUpdateTemplateKHR",
        "vkCmdPipelineBarrier2KHR", "vkCmdBeginRenderingKHR", "vkCmdBindDescriptorSets",
        "vkCreateGraphicsPipelines", "vkDestroyDevice"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        PFN_vkVoidFunctionLocal a = vkGetInstanceProcAddr((VkInstance)2, names[i]);
        PFN_vkVoidFunctionLocal b = vkGetDeviceProcAddr((VkDevice)1, names[i]);
        if (a != b) fprintf(stderr, "查找路径不一致：%s\n", names[i]);
        assert(a == b);
        assert(a != fake_gdpa((VkDevice)1, names[i]));
    }
    /* 经 GIPA 创建、经 GDPA 使用时仍必须捕获布局。 */
    typedef int (*Create)(void*, const void*, const void*, void**);
    Create create = (Create)vkGetInstanceProcAddr((VkInstance)2, "vkCreatePipelineLayout");
    VkDescriptorSetLayout dsl = (VkDescriptorSetLayout)0x3333;
    VkPipelineLayoutCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = 1; ci.pSetLayouts = &dsl;
    void* layout = NULL;
    assert(create((void*)1, &ci, NULL, &layout) == VK_SUCCESS);
    assert(meow_f72_lookup_dsl(layout, 0) == dsl);
    assert(vkGetInstanceProcAddr((VkInstance)2, "vkUnknownTest") == fake_other);
    assert(vkGetDeviceProcAddr((VkDevice)1, "vkUnknownTest") == fake_other);
    g_hooks = 0;
    assert(vkGetInstanceProcAddr((VkInstance)2, "vkCreatePipelineLayout") ==
           (PFN_vkVoidFunctionLocal)fake_create_pipeline);
    assert(vkGetDeviceProcAddr((VkDevice)1, "vkCreatePipelineLayout") ==
           (PFN_vkVoidFunctionLocal)fake_create_pipeline);
    g_hooks = 1;
    meow_f72_shutdown();
}
static void test_unavailable_gipa_command(void) {
    reset_state();
    assert(vkGetInstanceProcAddr((VkInstance)2, "vkCreateSemaphoreKHR") == NULL);
    assert(vkGetDeviceProcAddr((VkDevice)1, "vkDestroySemaphoreKHR") == NULL);
    unavailable_swapchain = 1;
    assert(vkGetInstanceProcAddr((VkInstance)2, "vkCreateSwapchainKHR") == NULL);
    unavailable_swapchain = 0;
    assert(vkGetInstanceProcAddr((VkInstance)2, "vkCreateSwapchainKHR") ==
           (PFN_vkVoidFunctionLocal)log_vkCreateSwapchainKHR);
    meow_f72_shutdown();
}
static void test_gipa_only(void) {
    reset_state();
    g_gdpa = NULL; g_dev_seen = VK_NULL_HANDLE;
    PFN_vkCreateDevice create = (PFN_vkCreateDevice)vkGetInstanceProcAddr((VkInstance)2, "vkCreateDevice");
    VkDeviceCreateInfo dci = {0};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    VkDevice dev = VK_NULL_HANDLE;
    assert(create((VkPhysicalDevice)3, &dci, NULL, &dev) == VK_SUCCESS);
    assert(g_dev_seen == dev && g_gdpa == fake_gdpa);
    typedef int (*CreateLayout)(void*, const void*, const void*, void**);
    CreateLayout create_layout = (CreateLayout)vkGetInstanceProcAddr((VkInstance)2, "vkCreatePipelineLayout");
    VkDescriptorSetLayout dsl = (VkDescriptorSetLayout)0x8888;
    VkPipelineLayoutCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = 1; ci.pSetLayouts = &dsl;
    void* layout = NULL;
    assert(create_layout(dev, &ci, NULL, &layout) == VK_SUCCESS);
    assert(meow_f72_lookup_dsl(layout, 0) == dsl);
    meow_f72_shutdown();
}
static void test_many_pipeline_layouts(void) {
    reset_state();
    void* layouts[1024];
    for (uintptr_t i = 0; i < 1024; ++i)
        layouts[i] = create_pipeline((VkDescriptorSetLayout)(0x30000 + i));
    for (uintptr_t i = 0; i < 1024; ++i) {
        assert(meow_f72_lookup_dsl(layouts[i], 0) == (VkDescriptorSetLayout)(0x30000 + i));
        assert(meow_f72_lookup_dsl(layouts[i], 1) == VK_NULL_HANDLE);
    }
    meow_f72_shutdown();
}
static void test_many_descriptor_layouts(void) {
    reset_state();
    void* layouts[1024];
    VkDescriptorSetLayout mirrors[1024];
    for (size_t i = 0; i < 1024; ++i) {
        layouts[i] = create_dsl(1);
        mirrors[i] = meow_f72_mirror_of((VkDescriptorSetLayout)layouts[i]);
        assert(mirrors[i] != VK_NULL_HANDLE);
    }
    /* 扩容不能销毁任何仍存活的 mirror。 */
    assert(destroyed_dsl == 0);
    for (size_t i = 0; i < 1024; ++i)
        assert(meow_f72_mirror_of((VkDescriptorSetLayout)layouts[i]) == mirrors[i]);
    for (size_t i = 0; i < 1024; i += 2)
        log_vkDestroyDescriptorSetLayout((void*)1, layouts[i], NULL);
    assert(destroyed_dsl == 1024); /* 每次分别销毁 mirror 和原始 DSL。 */
    for (size_t i = 1; i < 1024; i += 2)
        assert(meow_f72_mirror_of((VkDescriptorSetLayout)layouts[i]) == mirrors[i]);
    meow_f72_shutdown();
    assert(destroyed_dsl == 1536);
    meow_f72_shutdown();
    assert(destroyed_dsl == 1536); /* teardown 幂等、不能重复销毁。 */
}
static void test_pipeline_handle_reuse(void) {
    reset_state();
    void* layout = create_pipeline((VkDescriptorSetLayout)0x4444);
    assert(meow_f72_lookup_dsl(layout, 0) == (VkDescriptorSetLayout)0x4444);
    typedef void (*Destroy)(void*, void*, const void*);
    Destroy destroy = (Destroy)vkGetDeviceProcAddr((VkDevice)1, "vkDestroyPipelineLayout");
    VkAllocationCallbacks allocator = {0};
    destroy((void*)1, layout, &allocator);
    assert(destroyed_pipeline == 1 && last_allocator == &allocator);
    assert(meow_f72_lookup_dsl(layout, 0) == VK_NULL_HANDLE);
    next_pipeline = (uintptr_t)layout;
    void* reused = create_pipeline((VkDescriptorSetLayout)0x5555);
    assert(reused == layout);
    assert(meow_f72_lookup_dsl(reused, 0) == (VkDescriptorSetLayout)0x5555);
    meow_f72_shutdown();
    assert(meow_f72_lookup_dsl(reused, 0) == VK_NULL_HANDLE);
    /* 同一槽位/句柄在新设备周期中必须使用新映射。 */
    reset_state();
    reused = create_pipeline((VkDescriptorSetLayout)0x6666);
    assert(meow_f72_lookup_dsl(reused, 0) == (VkDescriptorSetLayout)0x6666);
    meow_f72_shutdown();
}
static void test_interned_handles(void) {
    reset_state();
    typedef void (*Destroy)(void*, void*, const void*);
    Destroy destroy = (Destroy)vkGetDeviceProcAddr((VkDevice)1, "vkDestroyPipelineLayout");
    void* same = create_pipeline((VkDescriptorSetLayout)0x3030);
    next_pipeline = (uintptr_t)same;
    assert(create_pipeline((VkDescriptorSetLayout)0x3030) == same);
    destroy((void*)1, same, NULL);
    assert(meow_f72_lookup_dsl(same, 0) == (VkDescriptorSetLayout)0x3030);
    destroy((void*)1, same, NULL);
    assert(meow_f72_lookup_dsl(same, 0) == VK_NULL_HANDLE);
    reset_state();
    void* hole = create_pipeline((VkDescriptorSetLayout)0x1010);
    void* shared = create_pipeline((VkDescriptorSetLayout)0x2020);
    destroy((void*)1, hole, NULL); /* 查重必须越过前方空槽。 */
    next_pipeline = (uintptr_t)shared;
    assert(create_pipeline((VkDescriptorSetLayout)0x2020) == shared);
    destroy((void*)1, shared, NULL);
    assert(meow_f72_lookup_dsl(shared, 0) == (VkDescriptorSetLayout)0x2020);
    destroy((void*)1, shared, NULL);
    assert(meow_f72_lookup_dsl(shared, 0) == VK_NULL_HANDLE);
    void* dsl = create_dsl(1);
    VkDescriptorSetLayout mirror = meow_f72_mirror_of((VkDescriptorSetLayout)dsl);
    next_dsl = (uintptr_t)dsl;
    assert(create_dsl(1) == dsl);
    log_vkDestroyDescriptorSetLayout((void*)1, dsl, NULL);
    assert(meow_f72_mirror_of((VkDescriptorSetLayout)dsl) == mirror && destroyed_dsl == 1);
    log_vkDestroyDescriptorSetLayout((void*)1, dsl, NULL);
    assert(meow_f72_mirror_of((VkDescriptorSetLayout)dsl) == VK_NULL_HANDLE && destroyed_dsl == 3);
    meow_f72_shutdown();
}
static void test_oom_rollback(void) {
    reset_state();
    VkDescriptorSetLayout dsl = (VkDescriptorSetLayout)0x7777;
    VkPipelineLayoutCreateInfo ci = {0};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = 1; ci.pSetLayouts = &dsl;
    VkAllocationCallbacks allocator = {0};
    void* out = NULL;
    fail_calloc = 1;
    assert(log_vkCreatePipelineLayout((void*)1, &ci, &allocator, &out) == VK_ERROR_OUT_OF_HOST_MEMORY);
    assert(out == NULL && destroyed_pipeline == 1 && last_allocator == &allocator);
    fail_realloc = 1;
    assert(log_vkCreatePipelineLayout((void*)1, &ci, &allocator, &out) == VK_ERROR_OUT_OF_HOST_MEMORY);
    assert(out == NULL && destroyed_pipeline == 2);
    void* live[256];
    for (size_t i = 0; i < 256; ++i) live[i] = create_pipeline(dsl);
    fail_realloc = 1;
    assert(log_vkCreatePipelineLayout((void*)1, &ci, &allocator, &out) == VK_ERROR_OUT_OF_HOST_MEMORY);
    assert(out == NULL && destroyed_pipeline == 3);
    for (size_t i = 0; i < 256; ++i) assert(meow_f72_lookup_dsl(live[i], 0) == dsl);
    VkDescriptorSetLayoutCreateInfo dci = {0};
    dci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    fail_realloc = 1;
    assert(log_vkCreateDescriptorSetLayout((void*)1, &dci, &allocator, &out) == VK_ERROR_OUT_OF_HOST_MEMORY);
    assert(out == NULL && destroyed_dsl == 1 && last_allocator == &allocator);
    void* push_layouts[256];
    VkDescriptorSetLayout mirrors[256];
    for (size_t i = 0; i < 256; ++i) {
        push_layouts[i] = create_dsl(1);
        mirrors[i] = meow_f72_mirror_of((VkDescriptorSetLayout)push_layouts[i]);
    }
    dci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    fail_realloc = 1;
    assert(log_vkCreateDescriptorSetLayout((void*)1, &dci, &allocator, &out) == VK_ERROR_OUT_OF_HOST_MEMORY);
    assert(out == NULL && destroyed_dsl == 2 && last_allocator == &allocator);
    for (size_t i = 0; i < 256; ++i)
        assert(meow_f72_mirror_of((VkDescriptorSetLayout)push_layouts[i]) == mirrors[i]);
    meow_f72_shutdown();
}
static void check_push(void* pipeline, VkDescriptorSetLayout expected) {
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    allocated_from = VK_NULL_HANDLE;
    g_f72_active = 0;
    g_f72_pools[0].pool = (VkDescriptorPool)1;
    int result = meow_f72_emulate_push_inner((void*)1, 0, pipeline, 0, 1, &w);
    g_f72_pools[0].pool = VK_NULL_HANDLE;
    g_f72_active = -1;
    assert(result == 1 && allocated_from == expected);
}
static void test_early_dsl_destroy(void) {
    reset_state();
    void* dsl = create_dsl(1);
    VkDescriptorSetLayout old = meow_f72_mirror_of(dsl);
    void* a = create_pipeline(dsl);
    void* b = create_pipeline(dsl);
    log_vkDestroyDescriptorSetLayout((void*)1, dsl, NULL);
    check_push(a, old);
    assert(destroyed_dsl == 1);
    log_vkDestroyPipelineLayout((void*)1, a, NULL);
    assert(destroyed_dsl == 1);
    check_push(b, old);
    log_vkDestroyPipelineLayout((void*)1, b, NULL);
    assert(destroyed_dsl == 2);
    meow_f72_shutdown();
    assert(destroyed_dsl == 2);
}
static void test_dsl_generation(void) {
    reset_state();
    void* dsl = create_dsl(1);
    VkDescriptorSetLayout old = meow_f72_mirror_of(dsl);
    void* a = create_pipeline(dsl);
    log_vkDestroyDescriptorSetLayout((void*)1, dsl, NULL);
    next_dsl = (uintptr_t)dsl;
    assert(create_dsl(1) == dsl);
    /* 模拟驱动给新一代原始 DSL 相同的值，但给镜像不同值。 */
    VkDescriptorSetLayout fresh = meow_f72_mirror_of(dsl);
    assert(fresh != old);
    void* b = create_pipeline(dsl);
    for (size_t i = 0; i < 512; ++i) create_dsl(0);
    check_push(a, old);
    check_push(b, fresh);
    log_vkDestroyPipelineLayout((void*)1, b, NULL);
    log_vkDestroyDescriptorSetLayout((void*)1, dsl, NULL);
    check_push(a, old);
    meow_f72_shutdown();
    assert(destroyed_dsl == 4);
}
static void setup_sync(void) {
    reset_state();
    meow_f69_forget_all();
    destroyed_fences = native_waits = idle_calls = wait_count = 0;
    submit_calls = native_count = reset_mask = 0;
    wait_rc = VK_TIMEOUT; status_rc = VK_NOT_READY; submit_rc = VK_SUCCESS;
    g_meow_last_queue = (void*)4;
    meow_f69_register_sem(10);
    meow_f69_register_sem(11);
}
static int signal_batch(uint32_t n, uint64_t value) {
    VkSemaphoreSubmitInfo sig[2] = {0};
    for (uint32_t i = 0; i < n; ++i) {
        sig[i].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        sig[i].semaphore = (VkSemaphore)(uintptr_t)(10 + i);
        sig[i].value = value;
        sig[i].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    }
    VkSubmitInfo2 info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .signalSemaphoreInfoCount = n, .pSignalSemaphoreInfos = sig};
    return meow_translate_queue_submit2((void*)3, 1, &info, 0);
}
static int wait_batch(uint32_t n, uint64_t v0, uint64_t v1, uint32_t flags) {
    VkSemaphore sems[] = {(VkSemaphore)10, (VkSemaphore)11};
    uint64_t values[] = {v0, v1};
    VkSemaphoreWaitInfo info = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .flags = flags,
        .semaphoreCount = n, .pSemaphores = sems, .pValues = values};
    return log_WaitSemaphores((void*)1, &info, 0);
}
static void test_shared_fence(void) {
    setup_sync();
    assert(signal_batch(2, 1) == VK_SUCCESS);
#ifdef MEOW_TEST_LEGACY_LAYOUT
    uint64_t f = meow_f69_wait_fence_for(10, 1);
    assert(f && f == meow_f69_wait_fence_for(11, 1));
#else
    MeowF69Batch* batch = meow_f69_batch_for(10, 1);
    assert(batch && batch == meow_f69_batch_for(11, 1));
    uint64_t f = batch->fence;
#endif
    meow_f69_forget_sem(10);
    assert(destroyed_fences == 0);
    meow_f69_borrow_ref(f);
    meow_f69_forget_sem(11);
    assert(destroyed_fences == 0);
    meow_f69_borrow_unref(f);
    assert(destroyed_fences == 1);
    setup_sync();
    submit_rc = VK_ERROR_DEVICE_LOST;
    assert(signal_batch(2, 1) == VK_ERROR_DEVICE_LOST);
    meow_f69_forget_all();
    assert(destroyed_fences == 1);
}
static void test_fence_pressure(void) {
    setup_sync();
    for (int i = 1; i <= 80; ++i) assert(signal_batch(2, i) == VK_SUCCESS);
    assert(destroyed_fences == 0);
    wait_rc = VK_SUCCESS;
    assert(wait_batch(2, 80, 80, 0) == VK_SUCCESS && wait_count == 1);
    status_rc = VK_SUCCESS;
    assert(signal_batch(1, 81) == VK_SUCCESS);
    uint64_t value = 0;
    assert(log_GetSemaphoreCounterValue((void*)1, 10, &value) == VK_SUCCESS && value == 81);
    assert(wait_batch(1, 1, 0, 0) == VK_SUCCESS);
    meow_f69_forget_all();
    assert(destroyed_fences == 81);
}
static void test_unmapped_wait(void) {
    setup_sync();
    assert(wait_batch(1, 42, 0, 0) == VK_TIMEOUT);
    assert(native_waits == 1 && idle_calls == 0);
    assert(signal_batch(1, 1) == VK_SUCCESS);
    wait_rc = VK_ERROR_DEVICE_LOST;
    assert(wait_batch(1, 1, 0, 0) == VK_ERROR_DEVICE_LOST);
    meow_f69_forget_all();
}
static void test_wait_any(void) {
    setup_sync();
    assert(signal_batch(2, 1) == VK_SUCCESS);
    assert(signal_batch(1, 2) == VK_SUCCESS);
    wait_rc = VK_SUCCESS;
    assert(wait_batch(2, 2, 1, VK_SEMAPHORE_WAIT_ANY_BIT) == VK_SUCCESS);
    assert(wait_count == 2 && wait_all == VK_FALSE);
    wait_rc = VK_TIMEOUT;
    assert(wait_batch(2, 2, 1, 0) == VK_TIMEOUT);
    meow_f69_forget_all();
}
static void test_fence_reaping(void) {
    setup_sync();
    for (int i = 1; i <= 64; ++i) assert(signal_batch(2, i) == VK_SUCCESS);
    status_rc = VK_ERROR_DEVICE_LOST;
    assert(signal_batch(1, 65) == VK_ERROR_DEVICE_LOST && submit_calls == 64);
    assert(destroyed_fences == 0);
    status_rc = VK_SUCCESS;
    assert(signal_batch(1, 65) == VK_SUCCESS);
    assert(destroyed_fences == 0); /* 另一条 timeline 仍持有前 64 个 fence。 */
    status_rc = VK_NOT_READY;
    assert(wait_batch(1, 64, 0, 0) == VK_SUCCESS);
    assert(wait_batch(1, 65, 0, 0) == VK_TIMEOUT);
    uint64_t v = 0;
    assert(log_GetSemaphoreCounterValue((void*)1, 10, &v) == VK_SUCCESS && v == 64);
    meow_f69_forget_sem(11);
    assert(destroyed_fences == 64);
    status_rc = VK_ERROR_DEVICE_LOST;
    assert(log_GetSemaphoreCounterValue((void*)1, 10, &v) == VK_ERROR_DEVICE_LOST);
    meow_f69_forget_all();
    assert(destroyed_fences == 65);
}
static void test_mixed_wait(void) {
    setup_sync();
    assert(signal_batch(1, 1) == VK_SUCCESS);
    assert(wait_batch(2, 1, 3, VK_SEMAPHORE_WAIT_ANY_BIT) == VK_TIMEOUT);
    assert(native_count == 1 && wait_count == 1 && !wait_all && !idle_calls);
    wait_rc = VK_SUCCESS;
    assert(wait_batch(2, 1, 3, VK_SEMAPHORE_WAIT_ANY_BIT) == VK_SUCCESS);
    assert(wait_batch(2, 1, 3, 0) == VK_TIMEOUT && native_count == 1);
    VkSemaphore sems[65]; uint64_t values[65];
    for (int i = 0; i < 65; ++i) { sems[i] = (VkSemaphore)(uintptr_t)(i+10); values[i] = 1; }
    VkSemaphoreWaitInfo info = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
        .semaphoreCount = 65, .pSemaphores = sems, .pValues = values};
    assert(log_WaitSemaphores((void*)1, &info, 0) == VK_TIMEOUT && native_count == 64);
    fail_calloc = 1;
    assert(log_WaitSemaphores((void*)1, &info, 0) == VK_ERROR_OUT_OF_HOST_MEMORY);
    meow_f69_forget_all();
}
static void test_initial_value(void) {
    setup_sync();
    VkSemaphoreTypeCreateInfo type = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
        .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 123};
    VkSemaphoreCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
    void* sem = NULL;
    assert(log_vkCreateSemaphore((void*)1, &ci, NULL, &sem) == VK_SUCCESS);
    uint64_t v = 0;
    assert(log_GetSemaphoreCounterValue((void*)1, (uintptr_t)sem, &v) == VK_SUCCESS && v == 123);
    assert(wait_batch(1, 0, 0, 0) == VK_SUCCESS && !native_waits && !idle_calls);
    meow_f69_forget_all();
}
static void test_submit_failure(void) {
    setup_sync();
    fail_calloc = 1;
    assert(signal_batch(2, 1) == VK_ERROR_OUT_OF_HOST_MEMORY && submit_calls == 0);
    assert(destroyed_fences == 1);
    assert(signal_batch(1, 1) == VK_SUCCESS);
    VkSemaphoreSubmitInfo prior = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = (VkSemaphore)10, .value = 1, .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    VkSubmitInfo2 info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1, .pWaitSemaphoreInfos = &prior};
    wait_rc = VK_ERROR_DEVICE_LOST;
    assert(meow_translate_queue_submit2((void*)3, 1, &info, 0) == VK_ERROR_DEVICE_LOST);
    assert(submit_calls == 1);
    meow_f69_forget_all();
    assert(destroyed_fences == 2);
}
#ifndef MEOW_TEST_LEGACY_LAYOUT
static void test_pool_queue(void) {
    setup_sync();
    g_f72_npools = 2;
    for (int i = 0; i < 2; ++i) {
        g_f72_pools[i].pool = (VkDescriptorPool)(uintptr_t)(i+1);
        g_f72_pools[i].used = 1;
        meow_f72_bind_submit((void*)(uintptr_t)(i+3), VK_NULL_HANDLE, 0, 1);
    }
    assert(meow_f72_quiesce_and_reclaim());
    assert(idle_calls == 1 && reset_mask == 2);
    assert(g_f72_pools[0].pending && !g_f72_pools[1].pending);
    g_f72_pools[0].pool = g_f72_pools[1].pool = VK_NULL_HANDLE;
    meow_f72_shutdown();
}
#endif
int main(int argc, char** argv) {
    const struct { const char* name; void (*run)(void); } cases[] = {
        {"lookup", test_lookup_paths}, {"gipa-only", test_gipa_only},
        {"gipa-unavailable", test_unavailable_gipa_command},
        {"pipeline-capacity", test_many_pipeline_layouts},
        {"descriptor-capacity", test_many_descriptor_layouts},
        {"handle-reuse", test_pipeline_handle_reuse}, {"interned-handles", test_interned_handles},
        {"oom", test_oom_rollback},
        {"early-dsl", test_early_dsl_destroy}, {"dsl-generation", test_dsl_generation},
        {"shared-fence", test_shared_fence}, {"fence-pressure", test_fence_pressure},
        {"unmapped-wait", test_unmapped_wait}, {"wait-any", test_wait_any},
        {"fence-reaping", test_fence_reaping}, {"mixed-wait", test_mixed_wait},
        {"initial-value", test_initial_value}, {"submit-failure", test_submit_failure},
#ifndef MEOW_TEST_LEGACY_LAYOUT
        {"pool-queue", test_pool_queue},
#endif
    };
    int ran = 0;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (argc > 1 && strcmp(argv[1], cases[i].name)) continue;
        cases[i].run();
        printf("通过：%s\n", cases[i].name);
        ++ran;
    }
    return ran ? 0 : 2;
}
