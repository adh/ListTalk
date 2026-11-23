/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2023 - 2026 Ales Hakl
 */

#include <ListTalk/vm/conditions.h>
#include <ListTalk/ListTalk.h>
#include <ListTalk/utils.h>

void LT_signal(LT_Value condition){
    LT_ThreadState* state = LT_thread_state();
    LT_ConditionHandlerFrame* frame;

    if (state->signaling){
        /* A condition signaled while handlers are already running (for
         * example an uncaught throw from inside a handler) must not
         * re-enter the handler stack, or signalling would recurse
         * forever. Skip handler dispatch; the caller falls through to
         * the debugger. */
        return;
    }
    state->signaling = 1;
    LT_UNWIND_PROTECT(
        {
            frame = LT__condition_handler_stack;
            while (frame != NULL){
                (void)LT_apply(
                    frame->handler,
                    LT_cons(condition, LT_NIL),
                    LT_NIL,
                    LT_NIL,
                    NULL
                );
                frame = frame->previous;
            }
        },
        {
            state->signaling = 0;
        }
    );
}

void LT_set_debugger_hook(LT_Value hook){
    LT_thread_state()->debugger_hook = hook;
}

void LT_invoke_debugger(LT_Value condition){
    LT_ThreadState* state = LT_thread_state();
    LT_Value hook = state->debugger_hook;

    if (hook == LT_NIL){
        return;
    }

    LT_WITH_DEBUGGER_HOOK(LT_NIL, {
        (void)LT_applyv(hook, condition, hook, LT_INVALID);
    });
}

LT_Value LT_current_restarts(void){
    LT_ListBuilder* builder = LT_ListBuilder_new();
    LT_RestartFrame* frame = LT__restart_stack;

    while (frame != NULL){
        LT_ListBuilder_append(builder, frame->restart);
        frame = frame->previous;
    }
    return LT_ListBuilder_value(builder);
}

LT_Value LT_find_restart(LT_Value name){
    LT_RestartFrame* frame = LT__restart_stack;

    while (frame != NULL){
        LT_Restart* restart = LT_Restart_from_value(frame->restart);
        if (LT_Restart_name(restart) == name){
            return frame->restart;
        }
        frame = frame->previous;
    }
    return LT_NIL;
}

LT_Value LT_invoke_restart(LT_Value name, LT_Value arguments){
    LT_Value restart_value;
    LT_Restart* restart;

    if (!LT_List_proper_p(arguments)){
        LT_error("LT_invoke_restart expects proper argument list");
    }

    restart_value = LT_find_restart(name);
    if (restart_value == LT_NIL){
        LT_error("No active restart with requested name");
    }

    restart = LT_Restart_from_value(restart_value);
    return LT_apply(
        LT_Restart_callable(restart),
        arguments,
        LT_NIL,
        LT_NIL,
        NULL
    );
}
