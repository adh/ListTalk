/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2023 - 2026 Ales Hakl
 */

#include <ListTalk/ListTalk.h>
#include <ListTalk/classes/Condition.h>
#include <ListTalk/classes/Primitive.h>
#include <ListTalk/vm/reader.h>
#include <ListTalk/classes/String.h>
#include <ListTalk/classes/Symbol.h>
#include <ListTalk/macros/arg_macros.h>
#include <ListTalk/vm/conditions.h>
#include <ListTalk/vm/error.h>
#include <ListTalk/vm/stack_trace.h>
#include <ListTalk/vm/throw_catch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>

static int fail(const char* message){
    fprintf(stderr, "FAIL: %s\n", message);
    return 1;
}

static int expect(int condition, const char* message){
    if (!condition){
        return fail(message);
    }
    return 0;
}

static int value_is_instance_of(LT_Value value, LT_Class* klass){
    return LT_Value_is_instance_of(value, (LT_Value)(uintptr_t)klass);
}

static int g_inner_calls = 0;
static int g_outer_calls = 0;
static int g_order_index = 0;
static int g_order[8];
static LT_Value g_seen_condition_inner = LT_NIL;
static LT_Value g_seen_condition_outer = LT_NIL;
static LT_Value g_error_test_tag = LT_NIL;
static LT_Value g_backtrace_test_tag = LT_NIL;
static char* g_backtrace_output = NULL;
static size_t g_backtrace_output_length = 0;
static int g_debugger_hook_calls = 0;
static LT_Value g_debugger_hook_condition = LT_NIL;
static LT_Value g_debugger_hook_original = LT_NIL;

static LT_Value debugger_hook_impl(
    LT_Value arguments,
    LT_Value invocation_context_kind,
    LT_Value invocation_context_data,
    LT_TailCallUnwindMarker* tail_call_unwind_marker
){
    LT_Value cursor = arguments;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, g_debugger_hook_condition);
    LT_OBJECT_ARG(cursor, g_debugger_hook_original);
    LT_ARG_END(cursor);
    g_debugger_hook_calls++;

    /* The hook must already be disabled while it is running. */
    LT_invoke_debugger(g_debugger_hook_condition);
    return LT_NIL;
}

static LT_Value read_one_with_source_file(const char* source, const char* source_file){
    LT_Reader* reader = LT_Reader_new(
        (LT_Value)(uintptr_t)LT_String_new_cstr((char*)source_file)
    );
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);
    return LT_Reader_readObject(reader, stream);
}

static void reset_state(void){
    g_inner_calls = 0;
    g_outer_calls = 0;
    g_order_index = 0;
    g_seen_condition_inner = LT_NIL;
    g_seen_condition_outer = LT_NIL;
}

static void reset_backtrace_output(void){
    free(g_backtrace_output);
    g_backtrace_output = NULL;
    g_backtrace_output_length = 0;
}

static LT_Value inner_handler_impl(LT_Value arguments,
                                   LT_Value invocation_context_kind,
                                   LT_Value invocation_context_data,
                                   LT_TailCallUnwindMarker* tail_call_unwind_marker){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);

    g_inner_calls += 1;
    g_seen_condition_inner = condition;
    g_order[g_order_index] = 1;
    g_order_index += 1;
    return LT_NIL;
}

static LT_Value outer_handler_impl(LT_Value arguments,
                                   LT_Value invocation_context_kind,
                                   LT_Value invocation_context_data,
                                   LT_TailCallUnwindMarker* tail_call_unwind_marker){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);

    g_outer_calls += 1;
    g_seen_condition_outer = condition;
    g_order[g_order_index] = 2;
    g_order_index += 1;
    return LT_NIL;
}

static LT_Value throwing_handler_impl(LT_Value arguments,
                                      LT_Value invocation_context_kind,
                                      LT_Value invocation_context_data,
                                      LT_TailCallUnwindMarker* tail_call_unwind_marker){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);
    LT_throw(condition, LT_TRUE);
}

static int g_uncaught_handler_calls = 0;

static LT_Value uncaught_throw_handler_impl(
    LT_Value arguments,
    LT_Value invocation_context_kind,
    LT_Value invocation_context_data,
    LT_TailCallUnwindMarker* tail_call_unwind_marker
){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);
    g_uncaught_handler_calls++;
    /* No LT_CATCH frame matches this tag anywhere up the stack. */
    LT_throw(LT_Symbol_new("uncaught-tag-from-handler"), LT_TRUE);
}

static LT_Value debugger_catch_hook_impl(
    LT_Value arguments,
    LT_Value invocation_context_kind,
    LT_Value invocation_context_data,
    LT_TailCallUnwindMarker* tail_call_unwind_marker
){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_OBJECT_ARG(cursor, g_debugger_hook_original);
    LT_ARG_END(cursor);
    LT_throw(LT_Symbol_new("debugger-caught"), condition);
}

static LT_Value catch_error_handler_impl(LT_Value arguments,
                                         LT_Value invocation_context_kind,
                                         LT_Value invocation_context_data,
                                         LT_TailCallUnwindMarker* tail_call_unwind_marker){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);
    LT_throw(g_error_test_tag, condition);
}

static LT_Value capture_backtrace_handler_impl(LT_Value arguments,
                                               LT_Value invocation_context_kind,
                                               LT_Value invocation_context_data,
                                               LT_TailCallUnwindMarker* tail_call_unwind_marker){
    LT_Value cursor = arguments;
    LT_Value condition;
    FILE* stream;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);

    reset_backtrace_output();
    stream = open_memstream(&g_backtrace_output, &g_backtrace_output_length);
    if (stream == NULL){
        LT_error("Unable to allocate backtrace capture stream");
    }
    LT_stack_trace_print(stream);
    fclose(stream);

    LT_throw(g_backtrace_test_tag, condition);
}

static LT_Value restart_echo_impl(LT_Value arguments,
                                  LT_Value invocation_context_kind,
                                  LT_Value invocation_context_data,
                                  LT_TailCallUnwindMarker* tail_call_unwind_marker){
    LT_Value cursor = arguments;
    LT_Value value;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, value);
    LT_ARG_END(cursor);
    return value;
}

static LT_Value make_test_restart(LT_Value name){
    return LT_Restart_new(
        name,
        LT_NIL,
        LT_cons(LT_Symbol_new("value"), LT_NIL),
        LT_Primitive_new(
            "restart-echo",
            "(value)",
            "return restart argument",
            restart_echo_impl
        )
    );
}

static LT_Value use_value_for_unbound_symbol_handler_impl(
    LT_Value arguments,
    LT_Value invocation_context_kind,
    LT_Value invocation_context_data,
    LT_TailCallUnwindMarker* tail_call_unwind_marker
){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);
    (void)condition;
    return LT_invoke_restart(
        LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "use-value"),
        LT_cons(LT_SmallInteger_new(41), LT_NIL)
    );
}

static LT_Value define_variable_for_unbound_symbol_handler_impl(
    LT_Value arguments,
    LT_Value invocation_context_kind,
    LT_Value invocation_context_data,
    LT_TailCallUnwindMarker* tail_call_unwind_marker
){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);
    (void)condition;
    return LT_invoke_restart(
        LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "define-variable"),
        LT_cons(LT_SmallInteger_new(41), LT_NIL)
    );
}

static LT_Value g_cerror_condition = LT_NIL;
static int g_cerror_continue_restart_seen = 0;

static LT_Value continue_cerror_handler_impl(
    LT_Value arguments,
    LT_Value invocation_context_kind,
    LT_Value invocation_context_data,
    LT_TailCallUnwindMarker* tail_call_unwind_marker
){
    LT_Value cursor = arguments;
    (void)invocation_context_kind;
    (void)invocation_context_data;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, g_cerror_condition);
    LT_ARG_END(cursor);
    g_cerror_continue_restart_seen =
        LT_find_restart(LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "continue"))
            != LT_NIL;
    return LT_invoke_restart(
        LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "continue"),
        LT_NIL
    );
}

static int test_signal_invokes_bound_handler_with_condition_value(void){
    LT_Value condition = LT_Symbol_new("condition-a");
    LT_Value inner_handler = LT_Primitive_new(
        "inner-handler",
        "(condition)",
        "condition test handler",
        inner_handler_impl
    );

    reset_state();
    LT_HANDLER_BIND(inner_handler, {
        LT_signal(condition);
    });

    if (expect(g_inner_calls == 1, "bound handler is called once")){
        return 1;
    }
    return expect(
        g_seen_condition_inner == condition,
        "handler receives signaled condition value"
    );
}

static int test_signal_runs_all_handlers_inside_out(void){
    LT_Value condition = LT_Symbol_new("condition-b");
    LT_Value inner_handler = LT_Primitive_new(
        "inner-handler",
        "(condition)",
        "condition test handler",
        inner_handler_impl
    );
    LT_Value outer_handler = LT_Primitive_new(
        "outer-handler",
        "(condition)",
        "condition test handler",
        outer_handler_impl
    );

    reset_state();
    LT_HANDLER_BIND(outer_handler, {
        LT_HANDLER_BIND(inner_handler, {
            LT_signal(condition);
        });
    });

    if (expect(g_inner_calls == 1, "inner handler called")){
        return 1;
    }
    if (expect(g_outer_calls == 1, "outer handler called")){
        return 1;
    }
    if (expect(g_order_index == 2, "both handlers recorded order")){
        return 1;
    }
    if (expect(g_order[0] == 1 && g_order[1] == 2, "handlers run inside-out")){
        return 1;
    }
    if (expect(g_seen_condition_inner == condition, "inner sees condition value")){
        return 1;
    }
    return expect(g_seen_condition_outer == condition, "outer sees condition value");
}

static int test_handler_bind_scope_is_removed_after_body(void){
    LT_Value condition = LT_Symbol_new("condition-c");
    LT_Value inner_handler = LT_Primitive_new(
        "inner-handler",
        "(condition)",
        "condition test handler",
        inner_handler_impl
    );

    reset_state();
    LT_HANDLER_BIND(inner_handler, {
        LT_signal(condition);
    });
    LT_signal(condition);

    return expect(
        g_inner_calls == 1,
        "handler only active during dynamic extent of handler-bind"
    );
}

static int test_handler_bind_scope_is_removed_on_non_local_exit(void){
    LT_Value tag = LT_Symbol_new("condition-tag");
    LT_Value caught = LT_FALSE;
    LT_Value throwing_handler = LT_Primitive_new(
        "throwing-handler",
        "(condition)",
        "throws condition as tag",
        throwing_handler_impl
    );

    reset_state();
    LT_CATCH(tag, caught, {
        LT_HANDLER_BIND(throwing_handler, {
            LT_signal(tag);
        });
    });
    LT_signal(tag);

    if (expect(caught == LT_TRUE, "handler non-local exit was caught")){
        return 1;
    }
    return expect(
        g_inner_calls == 0 && g_outer_calls == 0,
        "handler stack restored after non-local exit"
    );
}

static int test_restart_bind_pushes_active_restarts_inside_out(void){
    LT_Value outer_restart = make_test_restart(LT_Symbol_new("outer-restart"));
    LT_Value inner_restart = make_test_restart(LT_Symbol_new("inner-restart"));
    int failed = 0;

    LT_RESTART_BIND(outer_restart, {
        failed += expect(
            LT__restart_stack != NULL,
            "outer restart frame is active"
        );
        failed += expect(
            LT__restart_stack->restart == outer_restart,
            "outer restart is stack head"
        );
        failed += expect(
            LT__restart_stack->previous == NULL,
            "outer restart frame has no previous frame"
        );

        LT_RESTART_BIND(inner_restart, {
            failed += expect(
                LT__restart_stack != NULL,
                "inner restart frame is active"
            );
            failed += expect(
                LT__restart_stack->restart == inner_restart,
                "inner restart is stack head"
            );
            failed += expect(
                LT__restart_stack->previous != NULL
                    && LT__restart_stack->previous->restart == outer_restart,
                "restart stack keeps outer restart behind inner restart"
            );
        });

        failed += expect(
            LT__restart_stack != NULL
                && LT__restart_stack->restart == outer_restart,
            "inner restart frame is removed after dynamic extent"
        );
    });

    failed += expect(
        LT__restart_stack == NULL,
        "restart stack is empty after outer dynamic extent"
    );
    return failed;
}

static int test_restart_bind_scope_is_removed_on_non_local_exit(void){
    LT_Value restart = make_test_restart(LT_Symbol_new("restart-for-unwind"));
    LT_Value tag = LT_Symbol_new("restart-unwind-test");
    LT_Value caught = LT_NIL;
    int failed = 0;

    LT_CATCH(tag, caught, {
        LT_RESTART_BIND(restart, {
            failed += expect(
                LT__restart_stack != NULL
                    && LT__restart_stack->restart == restart,
                "restart is active before non-local exit"
            );
            LT_throw(tag, LT_TRUE);
        });
    });

    failed += expect(caught == LT_TRUE, "restart non-local exit was caught");
    failed += expect(
        LT__restart_stack == NULL,
        "restart stack restored after non-local exit"
    );
    return failed;
}

static int test_current_restarts_returns_active_restarts_inside_out(void){
    LT_Value outer_restart = make_test_restart(LT_Symbol_new("outer-restart"));
    LT_Value inner_restart = make_test_restart(LT_Symbol_new("inner-restart"));
    int failed = 0;

    failed += expect(
        LT_current_restarts() == LT_NIL,
        "current restarts is empty outside restart-bind"
    );

    LT_RESTART_BIND(outer_restart, {
        LT_RESTART_BIND(inner_restart, {
            LT_Value restarts = LT_current_restarts();

            failed += expect(
                LT_Pair_p(restarts),
                "current restarts returns a list"
            );
            failed += expect(
                LT_car(restarts) == inner_restart,
                "current restarts begins with innermost restart"
            );
            failed += expect(
                LT_Pair_p(LT_cdr(restarts))
                    && LT_car(LT_cdr(restarts)) == outer_restart,
                "current restarts keeps outer restart second"
            );
            failed += expect(
                LT_cdr(LT_cdr(restarts)) == LT_NIL,
                "current restarts list is proper"
            );
        });
    });

    failed += expect(
        LT_current_restarts() == LT_NIL,
        "current restarts is empty after restart-bind"
    );
    return failed;
}

static int test_find_and_invoke_restart_use_eq_name_matching(void){
    LT_Value name = LT_Symbol_new("use-value");
    LT_Value outer_restart = make_test_restart(name);
    LT_Value inner_restart = make_test_restart(name);
    LT_Value invoked = LT_NIL;
    int failed = 0;

    failed += expect(
        LT_find_restart(name) == LT_NIL,
        "find restart returns nil when no restart is active"
    );

    LT_RESTART_BIND(outer_restart, {
        failed += expect(
            LT_find_restart(name) == outer_restart,
            "find restart finds active restart by eq name"
        );

        LT_RESTART_BIND(inner_restart, {
            failed += expect(
                LT_find_restart(name) == inner_restart,
                "find restart returns innermost matching restart"
            );
            invoked = LT_invoke_restart(
                name,
                LT_cons(LT_SmallInteger_new(77), LT_NIL)
            );
            failed += expect(
                LT_Value_is_fixnum(invoked)
                    && LT_SmallInteger_value(invoked) == 77,
                "invoke restart applies matching restart callable"
            );
        });

        failed += expect(
            LT_find_restart(name) == outer_restart,
            "find restart resumes outer match after inner scope"
        );
    });

    return failed;
}

static int test_lt_error_signals_condition_to_handlers(void){
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-error-handler",
        "(condition)",
        "captures LT_error condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("error-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            LT_error("condition-probe");
        });
    });

    if (expect(LT_Value_class(caught) == &LT_Error_class, "LT_error emits Error condition")){
        return 1;
    }
    if (expect(
        strcmp(
            LT_String_value_cstr(
                LT_String_from_value(
                    LT_Object_slot_ref(caught, LT_Symbol_new("message"))
                )
            ),
            "condition-probe"
        ) == 0,
        "LT_error forwards condition message through LT_signal"
    )){
        return 1;
    }
    return expect(
        LT_Object_slot_ref(caught, LT_Symbol_new("args")) == LT_NIL,
        "LT_error emits empty argument list by default"
    );
}

static int test_unbound_symbol_error_identifies_symbol(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-unbound-symbol-handler",
        "(condition)",
        "captures unbound symbol condition",
        catch_error_handler_impl
    );
    LT_Value message;
    LT_Value args;
    LT_Value symbol;

    g_error_test_tag = LT_Symbol_new("unbound-symbol-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(
                read_one_with_source_file("missing-name", "fixtures/unbound.lt"),
                env,
                NULL
            );
        });
    });

    if (expect(
        LT_Value_class(caught) == &LT_Error_class,
        "unbound symbol evaluation emits Error condition"
    )){
        return 1;
    }

    message = LT_Object_slot_ref(caught, LT_Symbol_new("message"));
    if (expect(
        strcmp(
            LT_String_value_cstr(LT_String_from_value(message)),
            "Unbound symbol: missing-name"
        ) == 0,
        "unbound symbol message includes symbol name"
    )){
        return 1;
    }

    args = LT_Object_slot_ref(caught, LT_Symbol_new("args"));
    if (expect(LT_Pair_p(args), "unbound symbol error stores argument plist")){
        return 1;
    }
    if (expect(
        LT_car(args) == LT_Symbol_new("symbol"),
        "unbound symbol error stores symbol key"
    )){
        return 1;
    }
    symbol = LT_car(LT_cdr(args));
    if (expect(LT_Symbol_p(symbol), "unbound symbol error stores symbol value")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(symbol)), "missing-name") == 0,
        "unbound symbol error symbol value has missing name"
    );
}

static int test_unbound_symbol_use_value_restart_resumes_evaluation(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value handler = LT_Primitive_new(
        "use-value-for-unbound-symbol-handler",
        "(condition)",
        "invokes the unbound symbol use-value restart",
        use_value_for_unbound_symbol_handler_impl
    );
    LT_Value result = LT_NIL;

    LT_HANDLER_BIND(handler, {
        result = LT_eval(
            read_one_with_source_file("(+ missing-name 1)", "fixtures/unbound.lt"),
            env,
            NULL
        );
    });

    if (expect(
        LT_Value_is_fixnum(result) && LT_SmallInteger_value(result) == 42,
        "unbound symbol :use-value restart resumes surrounding evaluation"
    )){
        return 1;
    }
    return expect(
        LT_find_restart(LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "use-value"))
            == LT_NIL,
        "unbound symbol :use-value restart is removed after evaluation"
    );
}

static int test_unbound_symbol_define_variable_restart_defines_at_top_level(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value handler = LT_Primitive_new(
        "define-variable-for-unbound-symbol-handler",
        "(condition)",
        "invokes the unbound symbol define-variable restart",
        define_variable_for_unbound_symbol_handler_impl
    );
    LT_Value result = LT_NIL;
    LT_Value defined = LT_NIL;

    LT_HANDLER_BIND(handler, {
        result = LT_eval(
            read_one_with_source_file(
                "((lambda () (+ missing-name 1)))",
                "fixtures/unbound.lt"
            ),
            env,
            NULL
        );
    });

    if (expect(
        LT_Value_is_fixnum(result) && LT_SmallInteger_value(result) == 42,
        ":define-variable restart resumes surrounding evaluation"
    )){
        return 1;
    }
    if (expect(
        LT_Environment_lookup(env, LT_Symbol_new("missing-name"), &defined, NULL),
        ":define-variable restart creates a top-level binding"
    )){
        return 1;
    }
    return expect(
        LT_Value_is_fixnum(defined) && LT_SmallInteger_value(defined) == 41,
        ":define-variable top-level binding has the supplied value"
    );
}

static int test_cerror_continue_restart_resumes_call(void){
    LT_Value handler = LT_Primitive_new(
        "continue-cerror-handler",
        "(condition)",
        "invokes the cerror continue restart",
        continue_cerror_handler_impl
    );
    LT_Value message;
    LT_Value args;
    int resumed = 0;

    g_cerror_condition = LT_NIL;
    g_cerror_continue_restart_seen = 0;
    LT_HANDLER_BIND(handler, {
        LT_cerror("Correctable error", "value", LT_SmallInteger_new(17));
        resumed = 1;
    });

    if (expect(resumed, "LT_cerror returns after :continue restart")){
        return 1;
    }
    if (expect(
        g_cerror_continue_restart_seen,
        "LT_cerror establishes :continue while signaling"
    )){
        return 1;
    }
    if (expect(
        LT_Value_class(g_cerror_condition) == &LT_Error_class,
        "LT_cerror emits Error condition"
    )){
        return 1;
    }
    message = LT_Object_slot_ref(
        g_cerror_condition,
        LT_Symbol_new("message")
    );
    if (expect(
        strcmp(
            LT_String_value_cstr(LT_String_from_value(message)),
            "Correctable error"
        ) == 0,
        "LT_cerror preserves condition message"
    )){
        return 1;
    }
    args = LT_Object_slot_ref(g_cerror_condition, LT_Symbol_new("args"));
    if (expect(
        LT_Pair_p(args)
            && LT_car(args) == LT_Symbol_new("value")
            && LT_Pair_p(LT_cdr(args)),
        "LT_cerror preserves condition argument plist"
    )){
        return 1;
    }
    if (expect(
        LT_Value_is_fixnum(LT_car(LT_cdr(args)))
            && LT_SmallInteger_value(LT_car(LT_cdr(args))) == 17,
        "LT_cerror preserves condition argument value"
    )){
        return 1;
    }
    return expect(
        LT_find_restart(LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "continue"))
            == LT_NIL,
        "LT_cerror removes :continue after resuming"
    );
}

static int test_backtrace_prints_source_locations_and_expansion_chain(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "capture-backtrace-handler",
        "(condition)",
        "captures printed backtrace",
        capture_backtrace_handler_impl
    );

    reset_backtrace_output();
    g_backtrace_test_tag = LT_Symbol_new("backtrace-test-tag");

    (void)LT_eval(
        read_one_with_source_file(
            "(define-macro (boom) '(+ missing 1))",
            "fixtures/macros.lt"
        ),
        env,
        NULL
    );

    LT_CATCH(g_backtrace_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(
                read_one_with_source_file("(boom)", "fixtures/main.lt"),
                env,
                NULL
            );
        });
    });

    if (expect(
        LT_Value_class(caught) == &LT_Error_class,
        "backtrace test catches signaled error condition"
    )){
        return 1;
    }
    if (expect(g_backtrace_output != NULL, "backtrace test captured backtrace output")){
        return 1;
    }
    if (expect(
        strstr(g_backtrace_output, "Backtrace:\n") != NULL,
        "printed backtrace starts with header"
    )){
        return 1;
    }
    if (expect(
        strstr(g_backtrace_output, "eval expr=(+ missing 1)\n") != NULL,
        "printed backtrace includes expanded frame expression"
    )){
        return 1;
    }
    if (expect(
        strstr(g_backtrace_output, "    at fixtures/macros.lt:1:23\n") != NULL,
        "printed backtrace includes source location for expanded form"
    )){
        return 1;
    }
    if (expect(
        strstr(g_backtrace_output, "    expanded from (boom)\n") != NULL,
        "printed backtrace includes expansion chain"
    )){
        return 1;
    }
    return expect(
        strstr(g_backtrace_output, "      at fixtures/main.lt:1:1\n") != NULL,
        "printed backtrace indents original source location under expansion chain"
    );
}

static int test_error_builder_collects_named_arguments(void){
    LT_Value condition = LT_Error(
        "structured-error",
        "operator", LT_Symbol_new("quasiquote"),
        "form", LT_Symbol_new("unquote"),
        NULL
    );
    LT_Value args = LT_Object_slot_ref(condition, LT_Symbol_new("args"));

    if (expect(LT_Value_class(condition) == &LT_Error_class, "LT_Error builds Error condition")){
        return 1;
    }
    if (expect(LT_Pair_p(args), "LT_Error stores argument plist")){
        return 1;
    }
    if (expect(LT_car(args) == LT_Symbol_new("operator"), "LT_Error stores first key as symbol")){
        return 1;
    }
    if (expect(LT_car(LT_cdr(args)) == LT_Symbol_new("quasiquote"), "LT_Error stores first value")){
        return 1;
    }
    if (expect(LT_car(LT_cdr(LT_cdr(args))) == LT_Symbol_new("form"), "LT_Error stores second key")){
        return 1;
    }
    return expect(
        LT_car(LT_cdr(LT_cdr(LT_cdr(args)))) == LT_Symbol_new("unquote"),
        "LT_Error stores second value"
    );
}

static int test_subclass_responsibility_error_builder(void){
    LT_Value condition = LT_SubclassResponsibilityError("abstract method");
    LT_Value message = LT_Object_slot_ref(condition, LT_Symbol_new("message"));

    if (expect(
            LT_Value_class(condition) == &LT_SubclassResponsibilityError_class,
            "LT_SubclassResponsibilityError builds specific condition"
        )){
        return 1;
    }
    if (expect(
            LT_SubclassResponsibilityError_p(condition),
            "condition predicate recognizes SubclassResponsibilityError"
        )){
        return 1;
    }
    if (expect(
            value_is_instance_of(condition, &LT_Error_class),
            "SubclassResponsibilityError is an Error"
        )){
        return 1;
    }
    return expect(
        strcmp(
            LT_String_value_cstr(LT_String_from_value(message)),
            "abstract method"
        ) == 0,
        "SubclassResponsibilityError stores message"
    );
}

static int test_keyboard_interrupt_error_builder(void){
    LT_Value condition = LT_KeyboardInterrupt("keyboard interrupt");
    LT_Value message = LT_Object_slot_ref(condition, LT_Symbol_new("message"));

    if (expect(
            LT_Value_class(condition) == &LT_KeyboardInterrupt_class,
            "LT_KeyboardInterrupt builds specific condition"
        )){
        return 1;
    }
    if (expect(
            LT_KeyboardInterrupt_p(condition),
            "condition predicate recognizes KeyboardInterrupt"
        )){
        return 1;
    }
    if (expect(
            value_is_instance_of(condition, &LT_Error_class),
            "KeyboardInterrupt is an Error"
        )){
        return 1;
    }
    return expect(
        strcmp(
            LT_String_value_cstr(LT_String_from_value(message)),
            "keyboard interrupt"
        ) == 0,
        "KeyboardInterrupt stores message"
    );
}

static int test_keyboard_interrupt_enable_disable_api(void){
    LT_enable_KeyboardInterrupt();
    LT_disable_KeyboardInterrupt();
    return 0;
}

static int test_keyboard_interrupt_sigint_signals_condition(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-keyboard-interrupt-handler",
        "(condition)",
        "captures KeyboardInterrupt condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("keyboard-interrupt-test-tag");
    LT_enable_KeyboardInterrupt();
    raise(SIGINT);
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(read_one_with_source_file("42", "test.lt"), env, NULL);
        });
    });
    LT_disable_KeyboardInterrupt();

    return expect(
        LT_Value_class(caught) == &LT_KeyboardInterrupt_class,
        "SIGINT through LT_enable_KeyboardInterrupt emits KeyboardInterrupt"
    );
}

static int test_subclass_responsibility_api_signals_specific_error(void){
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-subclass-responsibility-handler",
        "(condition)",
        "captures subclass responsibility condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("subclass-responsibility-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            LT_subclass_responsibility_error();
        });
    });

    return expect(
        LT_Value_class(caught) == &LT_SubclassResponsibilityError_class,
        "LT_subclass_responsibility_error emits SubclassResponsibilityError"
    );
}

static int test_object_subclass_responsibility_signals_specific_error(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-object-subclass-responsibility-handler",
        "(condition)",
        "captures Object>>subclassResponsibility condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("object-subclass-responsibility-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(
                read_one_with_source_file(
                    "[#nil subclassResponsibility]",
                    "test.lt"
                ),
                env,
                NULL
            );
        });
    });

    return expect(
        LT_Value_class(caught) == &LT_SubclassResponsibilityError_class,
        "Object>>subclassResponsibility emits SubclassResponsibilityError"
    );
}

static int test_complex_number_abstract_methods_signal_specific_error(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-complex-subclass-responsibility-handler",
        "(condition)",
        "captures ComplexNumber subclass responsibility condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("complex-subclass-responsibility-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(
                read_one_with_source_file(
                    "(let () "
                    "  (define-class PlaceholderComplex (ComplexNumber) ()) "
                    "  [[PlaceholderComplex alloc] real])",
                    "test.lt"
                ),
                env,
                NULL
            );
        });
    });

    return expect(
        LT_Value_class(caught) == &LT_SubclassResponsibilityError_class,
        "ComplexNumber>>real emits SubclassResponsibilityError"
    );
}

static int test_datetime_abstract_methods_signal_specific_error(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-datetime-subclass-responsibility-handler",
        "(condition)",
        "captures DateTime subclass responsibility condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("datetime-subclass-responsibility-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(
                read_one_with_source_file(
                    "(let () "
                    "  (define-class PlaceholderDateTime (DateTime) ()) "
                    "  [[PlaceholderDateTime alloc] asInstant])",
                    "test.lt"
                ),
                env,
                NULL
            );
        });
    });

    return expect(
        LT_Value_class(caught) == &LT_SubclassResponsibilityError_class,
        "DateTime>>asInstant emits SubclassResponsibilityError"
    );
}

static int test_stream_abstract_methods_signal_specific_error(void){
    LT_Environment* env = LT_new_base_environment();
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-stream-subclass-responsibility-handler",
        "(condition)",
        "captures Stream subclass responsibility condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("stream-subclass-responsibility-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_eval(
                read_one_with_source_file(
                    "(let () "
                    "  (define-class PlaceholderStream (Stream) ()) "
                    "  [[PlaceholderStream alloc] close])",
                    "test.lt"
                ),
                env,
                NULL
            );
        });
    });

    return expect(
        LT_Value_class(caught) == &LT_SubclassResponsibilityError_class,
        "Stream>>close emits SubclassResponsibilityError"
    );
}

static int test_system_error_preserves_errno_and_strerror_message(void){
    LT_Value condition = LT_SystemError_new("open failed", ENOENT, LT_NIL);
    LT_Value message = LT_Object_slot_ref(condition, LT_Symbol_new("message"));
    LT_Value errnum = LT_Object_slot_ref(condition, LT_Symbol_new("errno"));
    const char* message_cstr =
        LT_String_value_cstr(LT_String_from_value(message));

    if (expect(
            LT_Value_class(condition) == &LT_SystemError_class,
            "LT_SystemError_new builds SystemError condition"
        )){
        return 1;
    }
    if (expect(
            LT_SmallInteger_value(errnum) == ENOENT,
            "SystemError preserves errno slot"
        )){
        return 1;
    }
    if (expect(
            strstr(message_cstr, "open failed") != NULL,
            "SystemError message includes operation message"
        )){
        return 1;
    }
    return expect(
        strstr(message_cstr, strerror(ENOENT)) != NULL,
        "SystemError message includes strerror(errno)"
    );
}

static int test_filestream_open_failure_signals_system_error(void){
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "catch-system-error-handler",
        "(condition)",
        "captures FileStream SystemError condition",
        catch_error_handler_impl
    );

    g_error_test_tag = LT_Symbol_new("system-error-test-tag");
    LT_CATCH(g_error_test_tag, caught, {
        LT_HANDLER_BIND(handler, {
            (void)LT_FileStream_newForInput(
                "/definitely-not-a-listtalk-directory/missing-file"
            );
        });
    });

    if (expect(
            LT_Value_class(caught) == &LT_SystemError_class,
            "FileStream open failure emits SystemError condition"
        )){
        return 1;
    }
    if (expect(
            LT_SmallInteger_value(
                LT_Object_slot_ref(caught, LT_Symbol_new("errno"))
            ) == ENOENT,
            "FileStream SystemError preserves errno"
        )){
        return 1;
    }
    return expect(
        strstr(
            LT_String_value_cstr(LT_String_from_value(
                LT_Object_slot_ref(caught, LT_Symbol_new("message"))
            )),
            strerror(ENOENT)
        ) != NULL,
        "FileStream SystemError message includes strerror(errno)"
    );
}

static int test_debugger_hook_is_scoped_and_disabled_during_invocation(void){
    LT_Value condition = LT_Condition("debugger hook test");
    LT_Value hook = LT_Primitive_new(
        "test-debugger-hook",
        "(condition original-hook)",
        "Record debugger hook invocation.",
        debugger_hook_impl
    );

    g_debugger_hook_calls = 0;
    g_debugger_hook_condition = LT_NIL;
    g_debugger_hook_original = LT_NIL;

    LT_WITH_DEBUGGER_HOOK(hook, {
        LT_invoke_debugger(condition);
        LT_invoke_debugger(condition);
    });

    if (expect(
            g_debugger_hook_calls == 2,
            "debugger hook is restored after each invocation"
        )){
        return 1;
    }
    if (expect(
            g_debugger_hook_condition == condition,
            "debugger hook receives condition"
        )){
        return 1;
    }
    if (expect(
            g_debugger_hook_original == hook,
            "debugger hook receives its original value"
        )){
        return 1;
    }

    LT_invoke_debugger(condition);
    return expect(
        g_debugger_hook_calls == 2,
        "debugger hook scope restores the previous nil hook"
    );
}

static int test_uncaught_throw_inside_handler_reaches_debugger_once(void){
    LT_Value tag = LT_Symbol_new("debugger-caught");
    LT_Value caught = LT_NIL;
    LT_Value handler = LT_Primitive_new(
        "uncaught-throw-handler",
        "(condition)",
        "Throws a tag that no catch frame matches.",
        uncaught_throw_handler_impl
    );
    LT_Value hook = LT_Primitive_new(
        "debugger-catch-hook",
        "(condition original-hook)",
        "Throws the debugger-caught tag from the debugger hook.",
        debugger_catch_hook_impl
    );

    g_uncaught_handler_calls = 0;
    g_debugger_hook_original = LT_NIL;

    LT_CATCH(tag, caught, {
        LT_WITH_DEBUGGER_HOOK(hook, {
            LT_HANDLER_BIND(handler, {
                LT_error("boom");
            });
        });
    });

    if (expect(
            caught != LT_NIL,
            "uncaught throw inside handler reaches the debugger hook"
        )){
        return 1;
    }
    return expect(
        g_uncaught_handler_calls == 1,
        "handler ran exactly once (signalling did not recurse)"
    );
}

int main(void){
    int failures = 0;

    LT_INIT();

    failures += test_signal_invokes_bound_handler_with_condition_value();
    failures += test_signal_runs_all_handlers_inside_out();
    failures += test_handler_bind_scope_is_removed_after_body();
    failures += test_handler_bind_scope_is_removed_on_non_local_exit();
    failures += test_restart_bind_pushes_active_restarts_inside_out();
    failures += test_restart_bind_scope_is_removed_on_non_local_exit();
    failures += test_current_restarts_returns_active_restarts_inside_out();
    failures += test_find_and_invoke_restart_use_eq_name_matching();
    failures += test_lt_error_signals_condition_to_handlers();
    failures += test_unbound_symbol_error_identifies_symbol();
    failures += test_unbound_symbol_use_value_restart_resumes_evaluation();
    failures += test_unbound_symbol_define_variable_restart_defines_at_top_level();
    failures += test_cerror_continue_restart_resumes_call();
    failures += test_backtrace_prints_source_locations_and_expansion_chain();
    failures += test_error_builder_collects_named_arguments();
    failures += test_subclass_responsibility_error_builder();
    failures += test_keyboard_interrupt_error_builder();
    failures += test_keyboard_interrupt_enable_disable_api();
    failures += test_keyboard_interrupt_sigint_signals_condition();
    failures += test_subclass_responsibility_api_signals_specific_error();
    failures += test_object_subclass_responsibility_signals_specific_error();
    failures += test_complex_number_abstract_methods_signal_specific_error();
    failures += test_datetime_abstract_methods_signal_specific_error();
    failures += test_stream_abstract_methods_signal_specific_error();
    failures += test_system_error_preserves_errno_and_strerror_message();
    failures += test_filestream_open_failure_signals_system_error();
    failures += test_debugger_hook_is_scoped_and_disabled_during_invocation();
    failures += test_uncaught_throw_inside_handler_reaches_debugger_once();

    if (failures == 0){
        puts("conditions tests passed");
        return 0;
    }

    fprintf(stderr, "%d conditions test(s) failed\n", failures);
    return 1;
}
