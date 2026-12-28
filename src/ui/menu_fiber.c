/* The Options pages beside a running online match (ui/options.c). Online nobody pauses everyone: the game goes on, so
 * the pages (their own loop, as everywhere else) run as a coroutine. Each frame the game's VBlank resumes them for one
 * of their frames; where they would present a frame and wait (ui_vsync, rt_vblank) they hand the thread back instead.
 * Windows fibers; elsewhere (macOS, Linux) ucontext. Either way the same thread, so the window, the GPU and the sound
 * are used as ever. */
#if !defined(_WIN32) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700 /* (macOS: ucontext is only declared with it) */
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE /* (MAP_ANON, which _XOPEN_SOURCE alone hides) */
#endif
#include "menu_fiber.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void *main_fiber, *fiber;
static void (*body)(void);
static int inside, done;

static void WINAPI entry(void *arg)
{
    (void)arg;
    body();
    done = 1;
    for (;;) SwitchToFiber(main_fiber); /* (never resumed again: deleted once it is done) */
}

int menu_fiber_start(void (*fn)(void))
{
    if (fiber || !fn) return 0;
    if (!main_fiber) {
        main_fiber = ConvertThreadToFiber(NULL);
        if (!main_fiber) main_fiber = GetCurrentFiber(); /* (already one) */
        if (!main_fiber) return 0;
    }
    body = fn;
    done = 0;
    fiber = CreateFiberEx(256 * 1024, 16 * 1024 * 1024, 0, entry, NULL); /* (the pages' loop: a deep stack reserved) */
    return fiber != NULL;
}

int menu_fiber_resume(void)
{
    if (!fiber || inside) return 0;
    inside = 1;
    SwitchToFiber(fiber);
    inside = 0;
    if (done) {
        DeleteFiber(fiber);
        fiber = NULL;
        return 1;
    }
    return 0;
}

int menu_fiber_active(void) { return fiber != NULL; }
int menu_fiber_inside(void) { return inside; }
void menu_fiber_yield(void) { if (inside) SwitchToFiber(main_fiber); }
#else
#if defined(__APPLE__)
#pragma clang diagnostic ignored "-Wdeprecated-declarations" /* (ucontext: deprecated in name only, still working) */
#endif
#include <stddef.h>
#include <sys/mman.h>
#if defined(__ANDROID__) && defined(__aarch64__)
/* Android's libc does not implement the UNIX context routines. Only a
 * cooperative call boundary is needed. Save AAPCS64 callee-saved registers
 * and floating point state. x18 belongs to Android and stays untouched. */
#include <stdint.h>
typedef struct {
    uint64_t regs[12], fp[8], sp, control, status;
} MenuContext;
static MenuContext main_ctx, fiber_ctx;
extern void switch_menu(MenuContext *from, MenuContext *to);
__asm__(
    ".text\n.p2align 2\n.hidden switch_menu\n.type switch_menu,%function\n"
    "switch_menu:\n"
    "stp x19,x20,[x0,#0]\n stp x21,x22,[x0,#16]\n"
    "stp x23,x24,[x0,#32]\n stp x25,x26,[x0,#48]\n"
    "stp x27,x28,[x0,#64]\n stp x29,x30,[x0,#80]\n"
    "stp d8,d9,[x0,#96]\n stp d10,d11,[x0,#112]\n"
    "stp d12,d13,[x0,#128]\n stp d14,d15,[x0,#144]\n"
    "mov x9,sp\n mrs x10,fpcr\n mrs x11,fpsr\n"
    "stp x9,x10,[x0,#160]\n str x11,[x0,#176]\n"
    "ldp x19,x20,[x1,#0]\n ldp x21,x22,[x1,#16]\n"
    "ldp x23,x24,[x1,#32]\n ldp x25,x26,[x1,#48]\n"
    "ldp x27,x28,[x1,#64]\n ldp x29,x30,[x1,#80]\n"
    "ldp d8,d9,[x1,#96]\n ldp d10,d11,[x1,#112]\n"
    "ldp d12,d13,[x1,#128]\n ldp d14,d15,[x1,#144]\n"
    "ldp x9,x10,[x1,#160]\n ldr x11,[x1,#176]\n"
    "msr fpcr,x10\n msr fpsr,x11\n mov sp,x9\n ret\n"
    ".size switch_menu,.-switch_menu\n");
#define swapcontext switch_menu
#else
#include <ucontext.h>
static ucontext_t main_ctx, fiber_ctx;
#endif

enum { STACK_SIZE = 16 * 1024 * 1024 }; /* (the pages' loop: a deep stack, as the Windows fiber reserves) */

static void *stack;
static void (*body)(void);
static int active, inside, done;

static void entry(void)
{
    body();
    done = 1;
    for (;;) swapcontext(&fiber_ctx, &main_ctx); /* (never resumed again: dropped once it is done) */
}

int menu_fiber_start(void (*fn)(void))
{
    if (active || !fn) return 0;
    if (!stack) {
        /* reserved once and kept: untouched pages cost nothing */
        stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (stack == MAP_FAILED) {
            stack = NULL;
            return 0;
        }
    }
#if defined(__ANDROID__) && defined(__aarch64__)
    fiber_ctx = (MenuContext){0};
    fiber_ctx.sp = (uintptr_t)stack + STACK_SIZE;
    fiber_ctx.regs[11] = (uintptr_t)entry;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fiber_ctx.control));
#else
    if (getcontext(&fiber_ctx) != 0) return 0;
    fiber_ctx.uc_stack.ss_sp = stack;
    fiber_ctx.uc_stack.ss_size = STACK_SIZE;
    fiber_ctx.uc_link = NULL;
    makecontext(&fiber_ctx, entry, 0);
#endif
    body = fn;
    done = 0;
    active = 1;
    return 1;
}

int menu_fiber_resume(void)
{
    if (!active || inside) return 0;
    inside = 1;
    swapcontext(&main_ctx, &fiber_ctx);
    inside = 0;
    if (done) {
        active = 0;
        return 1;
    }
    return 0;
}

int menu_fiber_active(void) { return active; }
int menu_fiber_inside(void) { return inside; }
void menu_fiber_yield(void) { if (inside) swapcontext(&fiber_ctx, &main_ctx); }
#endif
