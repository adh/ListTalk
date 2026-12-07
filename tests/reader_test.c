/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2023 - 2026 Ales Hakl
 */

#include <ListTalk/ListTalk.h>
#include <ListTalk/classes/Condition.h>
#include <ListTalk/classes/Dictionary.h>
#include <ListTalk/classes/Pair.h>
#include <ListTalk/classes/Package.h>
#include <ListTalk/vm/reader.h>
#include <ListTalk/classes/String.h>
#include <ListTalk/classes/Symbol.h>
#include <ListTalk/classes/SmallInteger.h>
#include <ListTalk/classes/Float.h>
#include <ListTalk/classes/Vector.h>
#include <ListTalk/classes/ByteVector.h>
#include <ListTalk/classes/Primitive.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include <string.h>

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

static int expect_symbol_print(LT_Value symbol, const char* expected, const char* message){
    FILE* file = tmpfile();
    char buffer[256];
    size_t length;

    if (file == NULL){
        return fail("tmpfile failed");
    }

    LT_Value_debugPrintOn(symbol, file);
    fflush(file);
    fseek(file, 0, SEEK_SET);
    length = fread(buffer, 1, sizeof(buffer) - 1, file);
    fclose(file);
    buffer[length] = '\0';

    return expect(strcmp(buffer, expected) == 0, message);
}

static char* debug_string_for_value(LT_Value value){
    char* buffer = NULL;
    size_t size = 0;
    FILE* stream = open_memstream(&buffer, &size);

    if (stream == NULL){
        fail("open_memstream failed");
        return NULL;
    }
    LT_Value_debugPrintOn(value, stream);
    fclose(stream);
    return buffer;
}

static LT_Value read_one(const char* source){
    LT_Reader* reader = LT_Reader_new(LT_NIL);
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);
    return LT_Reader_readObject(reader, stream);
}

static LT_Value read_one_data(const char* source){
    LT_Reader* reader = LT_Reader_new(LT_NIL);
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);
    LT_Reader_setFlags(reader, LT_READER_FLAG_DATA);
    return LT_Reader_readObject(reader, stream);
}

static LT_Value read_one_with_source_file(const char* source, const char* source_file){
    LT_Reader* reader = LT_Reader_new(
        (LT_Value)(uintptr_t)LT_String_new_cstr((char*)source_file)
    );
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);

    return LT_Reader_readObject(reader, stream);
}

static LT_Value LT__reader_error_tag = LT_NIL;

LT_DEFINE_PRIMITIVE(
    reader_error_handler,
    "reader-error-handler",
    "(condition)",
    "Throw caught reader condition for tests."
){
    LT_Value cursor = arguments;
    LT_Value condition;
    (void)tail_call_unwind_marker;

    LT_OBJECT_ARG(cursor, condition);
    LT_ARG_END(cursor);
    LT_throw(LT__reader_error_tag, condition);
}

static LT_Value read_one_catch_error(const char* source){
    LT_Value caught = LT_NIL;
    LT_Reader* reader = LT_Reader_new(LT_NIL);
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);

    LT_CATCH(LT__reader_error_tag, caught, {
        LT_HANDLER_BIND(LT_Primitive_from_static(&reader_error_handler), {
            (void)LT_Reader_readObject(reader, stream);
        });
    });
    return caught;
}

static LT_Value read_one_data_catch_error(const char* source){
    LT_Value caught = LT_NIL;
    LT_Reader* reader = LT_Reader_new(LT_NIL);
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);
    LT_Reader_setFlags(reader, LT_READER_FLAG_DATA);

    LT_CATCH(LT__reader_error_tag, caught, {
        LT_HANDLER_BIND(LT_Primitive_from_static(&reader_error_handler), {
            (void)LT_Reader_readObject(reader, stream);
        });
    });
    return caught;
}

static LT_Value read_all_data(const char* source){
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);
    return LT_Reader_read_stream_as_data(stream);
}

static LT_Value read_all_data_catch_error(const char* source){
    LT_Value caught = LT_NIL;
    LT_ReaderStream* stream = LT_ReaderStream_newForString(source);

    LT_CATCH(LT__reader_error_tag, caught, {
        LT_HANDLER_BIND(LT_Primitive_from_static(&reader_error_handler), {
            (void)LT_Reader_read_stream_as_data(stream);
        });
    });
    return caught;
}

static const char* condition_message_cstr(LT_Value condition){
    LT_Value message = LT_Object_slot_ref(condition, LT_Symbol_new("message"));
    return LT_String_value_cstr(LT_String_from_value(message));
}

static long long slot_fixnum_cstr(LT_Value object, const char* slot_name){
    LT_Value value = LT_Object_slot_ref(object, LT_Symbol_new((char*)slot_name));
    return LT_SmallInteger_value(value);
}

static int value_is_instance_of(LT_Value value, LT_Class* klass){
    return LT_Value_is_instance_of(value, (LT_Value)(uintptr_t)klass);
}

static int test_symbol(void){
    LT_Value value = read_one("alpha");
    LT_Symbol* symbol;

    if (expect(LT_Symbol_p(value), "symbol tag")){
        return 1;
    }
    if (expect(LT_Value_class(value) == &LT_Symbol_class, "symbol class")){
        return 1;
    }

    symbol = LT_Symbol_from_value(value);
    return expect(strcmp(LT_Symbol_name(symbol), "alpha") == 0, "symbol value");
}

static int test_string(void){
    LT_Value value = read_one("\"a\\n\\\"b\"");
    LT_String* string;

    if (expect(LT_Value_class(value) == &LT_String_class, "string class")){
        return 1;
    }

    string = LT_String_from_value(value);
    return expect(
        strcmp(LT_String_value_cstr(string), "a\n\"b") == 0,
        "string value"
    );
}

static int test_string_common_escapes(void){
    LT_Value value = read_one("\"\\a\\b\\f\\n\\r\\t\\v\\\\\\'\\\"\\?\\101\\x42!\\u03BB\\U01F600\"");
    LT_String* string;

    if (expect(LT_Value_class(value) == &LT_String_class, "string escapes class")){
        return 1;
    }

    string = LT_String_from_value(value);
    return expect(
        strcmp(LT_String_value_cstr(string), "\a\b\f\n\r\t\v\\'\"?AB!λ😀") == 0,
        "string common escape value"
    );
}

static int test_string_hex_escape_is_codepoint(void){
    LT_Value value = read_one("\"\\xFF\"");
    LT_String* string;

    if (expect(LT_Value_class(value) == &LT_String_class, "string hex escape class")){
        return 1;
    }

    string = LT_String_from_value(value);
    return expect(
        strcmp(LT_String_value_cstr(string), "ÿ") == 0,
        "string hex escape is unicode codepoint"
    );
}

static int test_string_hex_escape_is_two_digits(void){
    LT_Value value = read_one("\"\\xFFB\"");
    LT_String* string;

    if (expect(LT_Value_class(value) == &LT_String_class, "string fixed hex escape class")){
        return 1;
    }

    string = LT_String_from_value(value);
    return expect(
        strcmp(LT_String_value_cstr(string), "ÿB") == 0,
        "string fixed hex escape leaves following hex digit"
    );
}

static int test_nil_list(void){
    LT_Value value = read_one("()");
    return expect(value == LT_NIL, "empty list is nil");
}

static int test_proper_list(void){
    LT_Value list = read_one("(a b)");
    LT_Value tail;

    if (expect(LT_ImmutableList_p(list), "proper list head immutable list")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(list))), "a") == 0,
        "proper list first element"
    )){
        return 1;
    }

    tail = LT_cdr(list);
    if (expect(LT_ImmutableList_p(tail), "proper list second immutable list")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(tail))), "b") == 0,
        "proper list second element"
    )){
        return 1;
    }

    return expect(LT_cdr(tail) == LT_NIL, "proper list terminator");
}

static int test_dotted_pair(void){
    LT_Value pair = read_one("(a . b)");

    if (expect(LT_ImmutableList_p(pair), "dotted pair type")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(pair))), "a") == 0,
        "dotted pair car"
    )){
        return 1;
    }

    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_cdr(pair))), "b") == 0,
        "dotted pair cdr"
    );
}

static int test_comment_and_whitespace(void){
    LT_Value value = read_one("  ; comment here\n  token");
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "token") == 0,
        "comment and whitespace skipping"
    );
}

static int test_fixnum_literal(void){
    LT_Value value = read_one("12345");

    if (expect(LT_Value_is_fixnum(value), "fixnum tag")){
        return 1;
    }
    if (expect(LT_Value_class(value) == &LT_SmallInteger_class, "fixnum class")){
        return 1;
    }

    return expect(
        LT_SmallInteger_value(value) == 12345,
        "fixnum value"
    );
}

static int test_negative_fixnum_literal(void){
    LT_Value value = read_one("-42");

    if (expect(LT_Value_is_fixnum(value), "negative fixnum tag")){
        return 1;
    }

    return expect(
        LT_SmallInteger_value(value) == -42,
        "negative fixnum value"
    );
}

static int test_float_literal(void){
    LT_Value value = read_one("3.5");

    if (expect(LT_Float_p(value), "float tag")){
        return 1;
    }
    if (expect(LT_Value_class(value) == &LT_Float_class, "float class")){
        return 1;
    }

    return expect(
        LT_Float_value(value) == 3.5,
        "float value"
    );
}

static int test_big_integer_literal(void){
    LT_Value value = read_one("340282366920938463463374607431768211456");
    char* printed;

    if (expect(LT_Value_class(value) == &LT_BigInteger_class, "big integer class")){
        return 1;
    }

    printed = debug_string_for_value(value);
    return expect(
        strcmp(printed, "340282366920938463463374607431768211456") == 0,
        "big integer print"
    );
}

static int test_fraction_literal(void){
    LT_Value value = read_one("6/8");

    if (expect(LT_Value_class(value) == &LT_SmallFraction_class, "small fraction class")){
        return 1;
    }

    return expect(
        LT_SmallFraction_numerator(value) == 3
            && LT_SmallFraction_denominator(value) == 4,
        "fraction literal is reduced"
    );
}

static int test_fraction_canonicalizes_to_small_integer(void){
    LT_Value value = read_one("6/3");
    return expect(
        LT_Value_is_fixnum(value) && LT_SmallInteger_value(value) == 2,
        "fraction canonicalizes to integer"
    );
}

static int test_symbol_not_number(void){
    LT_Value value = read_one("123abc");

    if (expect(LT_Symbol_p(value), "mixed token is symbol")){
        return 1;
    }

    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "123abc") == 0,
        "mixed token symbol value"
    );
}

static int test_symbol_backslash_escape_allows_delimiters(void){
    LT_Value value = read_one("alpha\\ beta");

    if (expect(LT_Symbol_p(value), "escaped delimiter token is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "alpha beta") == 0,
        "escaped delimiter is part of symbol"
    );
}

static int test_symbol_backslash_escape_allows_pipe_and_backslash(void){
    LT_Value value = read_one("alpha\\|beta\\\\gamma");

    if (expect(LT_Symbol_p(value), "escaped pipe token is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "alpha|beta\\gamma") == 0,
        "escaped pipe and backslash are preserved in symbol"
    );
}

static int test_symbol_bar_quote_allows_delimiters(void){
    LT_Value value = read_one("|alpha beta|");

    if (expect(LT_Symbol_p(value), "bar-quoted token is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "alpha beta") == 0,
        "bar-quoted delimiter is part of symbol"
    );
}

static int test_symbol_bar_quote_preserves_quoted_colon_in_name(void){
    LT_Value value = read_one("|foo:bar|");

    if (expect(LT_Symbol_p(value), "bar-quoted colon token is symbol")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(value)) == LT_PACKAGE_LISTTALK,
        "bar-quoted colon stays in current package"
    )){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "foo:bar") == 0,
        "bar-quoted colon stays in symbol name"
    );
}

static int test_symbol_backslash_escape_preserves_colon_in_name(void){
    LT_Value value = read_one("foo\\:bar");

    if (expect(LT_Symbol_p(value), "escaped colon token is symbol")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(value)) == LT_PACKAGE_LISTTALK,
        "escaped colon stays in current package"
    )){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "foo:bar") == 0,
        "escaped colon stays in symbol name"
    );
}

static int test_quoted_dot_reads_as_symbol(void){
    LT_Value value = read_one("\\.");

    if (expect(LT_Symbol_p(value), "escaped dot token is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), ".") == 0,
        "escaped dot avoids dotted-pair syntax"
    );
}

static int test_escaped_dot_prefixed_symbol_does_not_expand_slot_accessor(void){
    LT_Value value = read_one("\\.foo");

    if (expect(LT_Symbol_p(value), "escaped dot-prefixed token is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), ".foo") == 0,
        "escaped dot-prefixed token stays literal"
    );
}

static int test_dynamic_variable_symbol_expands_to_dynamic_ref(void){
    LT_Value value = read_one("*dynamic*");
    LT_Value tail;
    LT_Value symbol;

    if (expect(LT_ImmutableList_p(value), "dynamic variable symbol expands to list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && LT_Symbol_package(LT_Symbol_from_value(LT_car(value)))
                == LT_PACKAGE_LISTTALK_IMPLEMENTATION
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "%dynamic-ref"
            ) == 0,
        "dynamic variable symbol expands to implementation %dynamic-ref"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "dynamic variable expansion has argument")){
        return 1;
    }
    symbol = LT_car(tail);
    if (expect(LT_Symbol_p(symbol), "dynamic variable expansion argument is symbol")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(symbol)), "*dynamic*") == 0,
        "dynamic variable expansion keeps original symbol"
    )){
        return 1;
    }
    return expect(LT_cdr(tail) == LT_NIL, "dynamic variable expansion arg list end");
}

static int test_package_prefixed_dynamic_variable_symbol_uses_local_part(void){
    LT_Value value = read_one("reader-dynamic-package:*dynamic*");
    LT_Value symbol;

    if (expect(LT_ImmutableList_p(value), "package-prefixed dynamic variable expands")){
        return 1;
    }
    symbol = LT_car(LT_cdr(value));
    if (expect(LT_Symbol_p(symbol), "package-prefixed dynamic argument is symbol")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(symbol)), "*dynamic*") == 0,
        "package-prefixed dynamic expansion uses local part"
    )){
        return 1;
    }
    return expect(
        strcmp(
            LT_Package_name(LT_Symbol_package(LT_Symbol_from_value(symbol))),
            "reader-dynamic-package"
        ) == 0,
        "package-prefixed dynamic expansion preserves package"
    );
}

static int test_quoted_dynamic_variable_symbol_does_not_expand(void){
    LT_Value pipe_quoted = read_one("|*dynamic*|");
    LT_Value backslash_escaped = read_one("\\*dynamic*");

    if (expect(LT_Symbol_p(pipe_quoted), "pipe-quoted dynamic token is symbol")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(pipe_quoted)), "*dynamic*") == 0,
        "pipe-quoted dynamic token keeps symbol name"
    )){
        return 1;
    }
    if (expect(
        LT_Symbol_p(backslash_escaped),
        "backslash-escaped dynamic token is symbol"
    )){
        return 1;
    }
    return expect(
        strcmp(
            LT_Symbol_name(LT_Symbol_from_value(backslash_escaped)),
            "*dynamic*"
        ) == 0,
        "backslash-escaped dynamic token keeps symbol name"
    );
}

static int test_single_star_symbol_does_not_expand_to_dynamic_ref(void){
    LT_Value value = read_one("*");

    if (expect(LT_Symbol_p(value), "single star token is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "*") == 0,
        "single star token keeps symbol name"
    );
}

static int test_dispatch_boolean_true(void){
    LT_Value value = read_one("#t");
    return expect(value == LT_TRUE, "dispatch #t");
}

static int test_dispatch_pathname_literal(void){
    LT_Value relative = read_one("#p\"foo//./bar\"");
    LT_Value absolute = read_one("#P\"/foo/../bar\"");
    char* relative_printed;
    char* absolute_printed;
    LT_Value relative_reparsed;
    LT_Value absolute_reparsed;

    if (expect(LT_RelativePathname_p(relative),
               "#p relative literal dispatches to RelativePathname")){
        return 1;
    }
    if (expect(LT_AbsolutePathname_p(absolute),
               "#p absolute literal dispatches to AbsolutePathname")){
        return 1;
    }
    if (expect(
            strcmp(LT_Pathname_value_cstr(LT_Pathname_from_value(relative)),
                   "./foo/bar") == 0,
            "#p literal uses shared pathname normalization"
        )){
        return 1;
    }
    relative_printed = debug_string_for_value(relative);
    absolute_printed = debug_string_for_value(absolute);
    if (relative_printed == NULL || absolute_printed == NULL){
        free(relative_printed);
        free(absolute_printed);
        return 1;
    }
    if (expect(strcmp(relative_printed, "#p\"./foo/bar\"") == 0,
               "RelativePathname prints as #p string syntax")
        || expect(strcmp(absolute_printed, "#p\"/bar\"") == 0,
                  "AbsolutePathname prints as #p string syntax")){
        free(relative_printed);
        free(absolute_printed);
        return 1;
    }
    relative_reparsed = read_one(relative_printed);
    absolute_reparsed = read_one(absolute_printed);
    free(relative_printed);
    free(absolute_printed);
    return expect(LT_Value_equal_p(relative, relative_reparsed),
                  "printed RelativePathname reads back equivalently")
        + expect(LT_Value_equal_p(absolute, absolute_reparsed),
                 "printed AbsolutePathname reads back equivalently");
}

static int test_dispatch_boolean_false(void){
    LT_Value value = read_one("#false");
    return expect(value == LT_FALSE, "dispatch #false");
}

static int test_dispatch_nil(void){
    LT_Value value = read_one("#nil");
    return expect(value == LT_NIL, "dispatch #nil");
}

static int test_dispatch_nil_short(void){
    LT_Value value = read_one("#n");
    return expect(value == LT_NIL, "dispatch #n");
}

static int test_dispatch_character_single(void){
    LT_Value value = read_one("#\\A");

    if (expect(LT_Character_p(value), "dispatch character single type")){
        return 1;
    }
    return expect(
        LT_Character_value(value) == (uint32_t)'A',
        "dispatch character single value"
    );
}

static int test_dispatch_character_named(void){
    LT_Value value = read_one("#\\space");

    if (expect(LT_Character_p(value), "dispatch character named type")){
        return 1;
    }
    return expect(
        LT_Character_value(value) == (uint32_t)' ',
        "dispatch character named value"
    );
}

static int test_dispatch_character_control_names(void){
    LT_Value end_of_transmission = read_one("#\\end-of-transmission");
    LT_Value mixed_case = read_one("#\\End-Of-Transmission");
    LT_Value rubout = read_one("#\\rubout");
    LT_Value next_line = read_one("#\\next-line");
    LT_Value file_separator = read_one("#\\file-separator");
    LT_Value information_separator_four = read_one("#\\information-separator-four");

    if (expect(
            LT_Character_p(end_of_transmission)
                && LT_Character_value(end_of_transmission) == UINT32_C(0x04),
            "dispatch character C0 control name"
        )){
        return 1;
    }
    if (expect(
            LT_Character_p(mixed_case)
                && LT_Character_value(mixed_case) == UINT32_C(0x04),
            "dispatch character control name is case folded"
        )){
        return 1;
    }
    if (expect(
            LT_Character_p(rubout)
                && LT_Character_value(rubout) == UINT32_C(0x7f),
            "dispatch character rubout alias"
        )){
        return 1;
    }
    if (expect(
            LT_Character_p(next_line)
                && LT_Character_value(next_line) == UINT32_C(0x85),
            "dispatch character C1 control name"
        )){
        return 1;
    }
    if (expect(
            LT_Character_p(file_separator)
                && LT_Character_value(file_separator) == UINT32_C(0x1c),
            "dispatch character ASCII information separator name"
        )){
        return 1;
    }
    return expect(
        LT_Character_p(information_separator_four)
            && LT_Character_value(information_separator_four) == UINT32_C(0x1c),
        "dispatch character Unicode information separator name"
    );
}

static int test_dispatch_character_unicode(void){
    LT_Value value = read_one("#\\u+03bb");

    if (expect(LT_Character_p(value), "dispatch character unicode type")){
        return 1;
    }
    return expect(
        LT_Character_value(value) == UINT32_C(0x03bb),
        "dispatch character unicode value"
    );
}

static int test_dispatch_character_delimiter_literals(void){
    LT_Value comma = read_one("#\\, ");
    LT_Value semicolon = read_one("#\\; ");
    LT_Value close_paren = read_one("(#\\))");

    if (expect(
            LT_Character_p(comma) && LT_Character_value(comma) == (uint32_t)',',
            "dispatch character comma delimiter literal"
        )){
        return 1;
    }
    if (expect(
            LT_Character_p(semicolon) && LT_Character_value(semicolon) == (uint32_t)';',
            "dispatch character semicolon delimiter literal"
        )){
        return 1;
    }
    if (expect(LT_Pair_p(close_paren), "dispatch character close paren inside list")){
        return 1;
    }
    close_paren = LT_car(close_paren);
    return expect(
        LT_Character_p(close_paren)
            && LT_Character_value(close_paren) == (uint32_t)')',
        "dispatch character close paren delimiter literal"
    );
}

static int test_dispatch_character_utf8_single_literal(void){
    LT_Value value = read_one("#\\λ ");

    if (expect(LT_Character_p(value), "dispatch character utf8 single type")){
        return 1;
    }
    return expect(
        LT_Character_value(value) == UINT32_C(0x03bb),
        "dispatch character utf8 single value"
    );
}

static int test_dispatch_character_literal_requires_separator(void){
    LT_Value value = read_one_catch_error("#\\;abc");

    if (expect(LT_ReaderError_p(value), "character delimiter literal requires separator")){
        return 1;
    }
    return expect(
        strcmp(
            condition_message_cstr(value),
            "Character literal expects delimiter after character"
        ) == 0,
        "character delimiter literal separator error message"
    );
}

static int test_dispatch_character_literal_rejects_whitespace(void){
    LT_Value value = read_one_catch_error("#\\ ");

    if (expect(LT_ReaderError_p(value), "character literal rejects raw whitespace")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Invalid character literal") == 0,
        "character literal raw whitespace error message"
    );
}

static int test_dispatch_bang_comment(void){
    LT_Value value = read_one("#! read-comment\nalpha");
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "alpha") == 0,
        "dispatch #! line comment"
    );
}

static int test_dispatch_binary_number(void){
    LT_Value value = read_one("#b101010");
    return expect(
        LT_Value_is_fixnum(value) && LT_SmallInteger_value(value) == 42,
        "dispatch #b parses binary integer"
    );
}

static int test_dispatch_binary_number_requires_token(void){
    LT_Value value = read_one_catch_error("#b\"");

    if (expect(
        LT_ReaderError_p(value),
        "dispatch #b delimiter signals reader error"
    )){
        return 1;
    }
    if (expect(
        !LT_IncompleteInputSyntaxError_p(value),
        "dispatch #b delimiter is not incomplete input"
    )){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Numeric dispatch macro expects token") == 0,
        "dispatch #b delimiter error message"
    );
}

static int test_dispatch_octal_number(void){
    LT_Value value = read_one("#o52");
    return expect(
        LT_Value_is_fixnum(value) && LT_SmallInteger_value(value) == 42,
        "dispatch #o parses octal integer"
    );
}

static int test_dispatch_hex_fraction(void){
    LT_Value value = read_one("#x10/c");
    return expect(
        LT_Value_class(value) == &LT_SmallFraction_class
            && LT_SmallFraction_numerator(value) == 4
            && LT_SmallFraction_denominator(value) == 3,
        "dispatch #x parses hexadecimal fraction"
    );
}

static int test_dispatch_explicit_radix_number(void){
    LT_Value value = read_one("#16r2a");
    return expect(
        LT_Value_is_fixnum(value) && LT_SmallInteger_value(value) == 42,
        "dispatch #16r parses explicit radix integer"
    );
}

static int test_radix_prefixed_number_literals(void){
    LT_Value binary = read_one("2#1010");
    LT_Value base36 = read_one("36#ZZ");
    LT_Value hex = read_one("16#ff");
    int failed = 0;

    failed += expect(
        LT_Value_is_fixnum(binary) && LT_SmallInteger_value(binary) == 10,
        "2#1010 reads as binary 10"
    );
    failed += expect(
        LT_Value_is_fixnum(base36) && LT_SmallInteger_value(base36) == 1295,
        "36#ZZ reads as base-36 1295"
    );
    failed += expect(
        LT_Value_is_fixnum(hex) && LT_SmallInteger_value(hex) == 255,
        "16#ff reads as hexadecimal 255"
    );
    return failed;
}

static int test_invalid_radix_prefixes_stay_symbols(void){
    return expect(
        LT_Symbol_p(read_one("1#2"))
            && LT_Symbol_p(read_one("2#1.5"))
            && LT_Symbol_p(read_one("foo#bar")),
        "invalid radix prefixes read as symbols"
    );
}

static int test_special_float_literals(void){
    LT_Value pos_inf = read_one("+inf.0");
    LT_Value neg_inf = read_one("-inf.0");
    LT_Value nan = read_one("+nan.0");
    LT_Value upper = read_one("+INF.0");
    int failed = 0;

    failed += expect(
        LT_Float_p(pos_inf) && isinf(LT_Float_value(pos_inf)) > 0,
        "+inf.0 reads as positive infinity"
    );
    failed += expect(
        LT_Float_p(neg_inf) && LT_Float_value(neg_inf) == -INFINITY,
        "-inf.0 reads as negative infinity"
    );
    failed += expect(
        LT_Float_p(nan) && isnan(LT_Float_value(nan)),
        "+nan.0 reads as NaN"
    );
    failed += expect(
        LT_Float_p(upper) && isinf(LT_Float_value(upper)) > 0,
        "special float literals are case-insensitive"
    );
    return failed;
}

static int test_nonfinite_float_prints_readable_literal(void){
    LT_Value reread;
    int failed = 0;

    failed += expect(
        strcmp(LT_Number_to_string(LT_Float_new(INFINITY)), "+inf.0") == 0,
        "positive infinity prints as +inf.0"
    );
    failed += expect(
        strcmp(LT_Number_to_string(LT_Float_new(-INFINITY)), "-inf.0") == 0,
        "negative infinity prints as -inf.0"
    );
    failed += expect(
        strcmp(LT_Number_to_string(LT_Float_new((double)NAN)), "+nan.0") == 0,
        "NaN prints as +nan.0"
    );

    reread = read_one(debug_string_for_value(read_one("-inf.0")));
    failed += expect(
        LT_Float_p(reread) && LT_Float_value(reread) == -INFINITY,
        "printed -inf.0 reads back as negative infinity"
    );
    return failed;
}

static int test_dispatch_argument_rejected_for_non_argument_macro(void){
    LT_Value value = read_one_catch_error("#2x2a");

    if (expect(LT_ReaderError_p(value), "unsupported dispatch argument signals reader error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Dispatch macro does not accept numeric argument") == 0,
        "unsupported dispatch argument message"
    );
}

static int test_rectangular_complex_literal(void){
    LT_Value value = read_one("0+1i");
    char* printed;

    if (expect(LT_Value_class(value) == &LT_ExactComplexNumber_class, "rectangular complex is exact")){
        return 1;
    }
    printed = debug_string_for_value(value);
    return expect(strcmp(printed, "0+1i") == 0, "rectangular complex print");
}

static int test_pure_imaginary_complex_literal(void){
    LT_Value value = read_one("-2i");
    char* printed;

    if (expect(LT_Value_class(value) == &LT_ExactComplexNumber_class, "pure imaginary complex is exact")){
        return 1;
    }
    printed = debug_string_for_value(value);
    return expect(strcmp(printed, "0-2i") == 0, "pure imaginary complex print");
}

static int test_polar_complex_literal(void){
    LT_Value value = read_one("1@3.14");

    if (expect(LT_Value_class(value) == &LT_InexactComplexNumber_class, "polar complex is inexact")){
        return 1;
    }
    return expect(
        fabs(LT_InexactComplexNumber_real(value) + 0.9999987317275395) < 1e-12
            && fabs(LT_InexactComplexNumber_imaginary(value) - 0.0015926529164868282) < 1e-12,
        "polar complex value"
    );
}

static int test_dispatch_complex_literal(void){
    LT_Value value = read_one("#C(1 1)");
    char* printed;

    if (expect(LT_Value_class(value) == &LT_ExactComplexNumber_class, "#C exact complex class")){
        return 1;
    }
    printed = debug_string_for_value(value);
    return expect(strcmp(printed, "1+1i") == 0, "#C exact complex print");
}

static int test_dictionary_dispatch_literal(void){
    LT_Value value = read_one("#D(\"a\" 1 \"b\" 2 \"a\" 3)");
    LT_ImmutableDictionary* immutable;
    LT_Dictionary* dictionary;
    LT_Value fetched = LT_NIL;

    if (expect(
        LT_Value_class(value) == &LT_ImmutableDictionary_class,
        "#D returns immutable dictionary"
    )){
        return 1;
    }

    immutable = LT_ImmutableDictionary_from_value(value);
    dictionary = (LT_Dictionary*)immutable;
    if (expect(LT_Dictionary_size(dictionary) == 2, "#D dictionary size")){
        return 1;
    }
    if (expect(
        LT_Dictionary_at(
            dictionary,
            (LT_Value)(uintptr_t)LT_String_new_cstr("a"),
            &fetched
        ),
        "#D dictionary structural key lookup"
    )){
        return 1;
    }
    return expect(
        LT_Value_is_fixnum(fetched) && LT_SmallInteger_value(fetched) == 3,
        "#D dictionary duplicate key keeps last value"
    );
}

static int test_dictionary_dispatch_literal_rejects_odd_forms(void){
    LT_Value value = read_one_catch_error("#D(\"a\" 1 \"b\")");

    if (expect(LT_ReaderError_p(value), "#D odd forms signal reader error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "#D expects an even number of forms") == 0,
        "#D odd forms message"
    );
}

static int test_immutable_dictionary_prints_readable_dispatch_literal(void){
    LT_Value value = read_one("#D(\"a\" 1 \"b\" 2)");
    char* printed = debug_string_for_value(value);
    LT_Value reparsed;
    LT_Value fetched = LT_NIL;

    if (printed == NULL){
        return 1;
    }
    if (expect(strncmp(printed, "#D(", 3) == 0, "immutable dictionary prints #D")){
        free(printed);
        return 1;
    }

    reparsed = read_one(printed);
    free(printed);
    if (expect(
        LT_Value_class(reparsed) == &LT_ImmutableDictionary_class,
        "printed #D reads back immutable dictionary"
    )){
        return 1;
    }
    if (expect(
        LT_Dictionary_at(
            LT_Dictionary_from_value(reparsed),
            (LT_Value)(uintptr_t)LT_String_new_cstr("b"),
            &fetched
        ),
        "printed #D reads back entries"
    )){
        return 1;
    }
    return expect(
        LT_Value_is_fixnum(fetched) && LT_SmallInteger_value(fetched) == 2,
        "printed #D reads back value"
    );
}

static int test_quote_syntax(void){
    LT_Value value = read_one("'a");
    LT_Value tail;

    if (expect(LT_ImmutableList_p(value), "quote syntax returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "quote"
            ) == 0,
        "quote syntax head symbol"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "quote syntax has single argument")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(tail))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(tail))),
                "a"
            ) == 0,
        "quote syntax quoted value"
    )){
        return 1;
    }

    return expect(LT_cdr(tail) == LT_NIL, "quote syntax argument list end");
}

static int test_quasiquote_syntax(void){
    LT_Value value = read_one("`a");
    LT_Value tail;

    if (expect(LT_ImmutableList_p(value), "quasiquote syntax returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "quasiquote"
            ) == 0,
        "quasiquote syntax head symbol"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "quasiquote syntax has single argument")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(tail))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(tail))),
                "a"
            ) == 0,
        "quasiquote syntax quoted value"
    )){
        return 1;
    }

    return expect(LT_cdr(tail) == LT_NIL, "quasiquote syntax argument list end");
}

static int test_unquote_syntax(void){
    LT_Value value = read_one(",a");
    LT_Value tail;

    if (expect(LT_ImmutableList_p(value), "unquote syntax returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "unquote"
            ) == 0,
        "unquote syntax head symbol"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "unquote syntax has single argument")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(tail))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(tail))),
                "a"
            ) == 0,
        "unquote syntax argument value"
    )){
        return 1;
    }

    return expect(LT_cdr(tail) == LT_NIL, "unquote syntax argument list end");
}

static int test_unquote_splicing_syntax(void){
    LT_Value value = read_one(",@a");
    LT_Value tail;

    if (expect(LT_ImmutableList_p(value), "unquote-splicing syntax returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "unquote-splicing"
            ) == 0,
        "unquote-splicing syntax head symbol"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "unquote-splicing syntax has single argument")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(tail))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(tail))),
                "a"
            ) == 0,
        "unquote-splicing syntax argument value"
    )){
        return 1;
    }

    return expect(
        LT_cdr(tail) == LT_NIL,
        "unquote-splicing syntax argument list end"
    );
}

static int test_quote_syntax_in_user_package_uses_listtalk_quote(void){
    LT_Value value = LT_NIL;

    LT_WITH_PACKAGE(LT_PACKAGE_LISTTALK_USER, {
        value = read_one("'a");
    });

    if (expect(LT_ImmutableList_p(value), "quote syntax in user package returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "quote"
            ) == 0,
        "quote syntax in user package uses quote symbol"
    )){
        return 1;
    }
    return expect(
        LT_Symbol_package(LT_Symbol_from_value(LT_car(value))) == LT_PACKAGE_LISTTALK,
        "quote syntax in user package targets ListTalk quote symbol"
    );
}

static int test_closure_syntax_empty(void){
    LT_Value value = read_one("{}");

    if (expect(LT_ImmutableList_p(value), "empty closure syntax returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "%closure"
            ) == 0,
        "empty closure syntax head symbol"
    )){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(LT_car(value)))
            == LT_PACKAGE_LISTTALK_IMPLEMENTATION,
        "empty closure syntax targets implementation package"
    )){
        return 1;
    }
    return expect(LT_cdr(value) == LT_NIL, "empty closure syntax has no body");
}

static int test_closure_syntax_values(void){
    LT_Value value = read_one("{alpha 42 \"body\"}");
    LT_Value cursor;

    if (expect(LT_ImmutableList_p(value), "closure syntax returns list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "%closure"
            ) == 0,
        "closure syntax head symbol"
    )){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(LT_car(value)))
            == LT_PACKAGE_LISTTALK_IMPLEMENTATION,
        "closure syntax targets implementation package"
    )){
        return 1;
    }

    cursor = LT_cdr(value);
    if (expect(LT_ImmutableList_p(cursor), "closure syntax first body cons")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(cursor))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(cursor))),
                "alpha"
            ) == 0,
        "closure syntax first body value"
    )){
        return 1;
    }

    cursor = LT_cdr(cursor);
    if (expect(LT_ImmutableList_p(cursor), "closure syntax second body cons")){
        return 1;
    }
    if (expect(
        LT_Value_is_fixnum(LT_car(cursor))
            && LT_SmallInteger_value(LT_car(cursor)) == 42,
        "closure syntax second body value"
    )){
        return 1;
    }

    cursor = LT_cdr(cursor);
    if (expect(LT_ImmutableList_p(cursor), "closure syntax third body cons")){
        return 1;
    }
    if (expect(
        LT_Value_class(LT_car(cursor)) == &LT_String_class
            && strcmp(
                LT_String_value_cstr(LT_String_from_value(LT_car(cursor))),
                "body"
            ) == 0,
        "closure syntax third body value"
    )){
        return 1;
    }

    return expect(LT_cdr(cursor) == LT_NIL, "closure syntax body list end");
}

static int test_closure_syntax_in_user_package_uses_implementation_closure(void){
    LT_Value value = LT_NIL;

    LT_WITH_PACKAGE(LT_PACKAGE_LISTTALK_USER, {
        value = read_one("{}");
    });

    if (expect(LT_ImmutableList_p(value), "closure syntax in user package returns list")){
        return 1;
    }
    return expect(
        LT_Symbol_package(LT_Symbol_from_value(LT_car(value)))
            == LT_PACKAGE_LISTTALK_IMPLEMENTATION,
        "closure syntax in user package targets implementation package"
    );
}

static int test_symbol_package_interning(void){
    LT_Value default_symbol = LT_Symbol_new("alpha");
    LT_Value listtalk_symbol = LT_Symbol_new_in(LT_PACKAGE_LISTTALK, "alpha");
    LT_Value keyword_symbol = LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "alpha");

    if (expect(default_symbol == listtalk_symbol, "default symbol package")){
        return 1;
    }
    if (expect(default_symbol != keyword_symbol, "symbols differ by package")){
        return 1;
    }

    return expect(
        LT_Symbol_package(LT_Symbol_from_value(keyword_symbol))
            == LT_PACKAGE_KEYWORD,
        "symbol stores package"
    );
}

static int test_reader_uses_thread_local_current_package(void){
    LT_Package* package = LT_Package_new("reader-test-package");
    LT_Value scoped_symbol = LT_NIL;
    LT_Value default_symbol;
    const char* name = "__reader_scoped_only__";

    LT_WITH_PACKAGE(package, {
        scoped_symbol = read_one(name);
    });
    default_symbol = read_one(name);

    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(scoped_symbol)) == package,
        "reader interns unqualified symbol in current package"
    )){
        return 1;
    }
    return expect(
        LT_Symbol_package(LT_Symbol_from_value(default_symbol)) == LT_PACKAGE_LISTTALK,
        "reader restores previous package after LT_WITH_PACKAGE"
    );
}

static int test_reader_rejects_unqualified_symbol_without_current_package(void){
    LT_Value value = LT_NIL;

    LT_WITH_PACKAGE(NULL, {
        value = read_one_catch_error("alpha");
    });

    if (expect(
        LT_ReaderError_p(value),
        "nil current package rejects unqualified symbol"
    )){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Unqualified symbol without current package") == 0,
        "nil current package unqualified symbol error message"
    );
}

static int test_reader_accepts_fully_qualified_symbol_without_current_package(void){
    LT_Value value = LT_NIL;
    LT_Symbol* symbol;

    LT_WITH_PACKAGE(NULL, {
        value = read_one("nil-current-reader:alpha");
    });

    if (expect(LT_Symbol_p(value), "nil current package reads qualified symbol")){
        return 1;
    }
    symbol = LT_Symbol_from_value(value);
    if (expect(strcmp(LT_Symbol_name(symbol), "alpha") == 0, "qualified symbol name")){
        return 1;
    }
    return expect(
        strcmp(LT_Package_name(LT_Symbol_package(symbol)), "nil-current-reader") == 0,
        "qualified symbol package without current package"
    );
}

static int test_reader_accepts_keyword_without_current_package(void){
    LT_Value value = LT_NIL;

    LT_WITH_PACKAGE(NULL, {
        value = read_one(":alpha");
    });

    if (expect(LT_Symbol_p(value), "nil current package reads keyword")){
        return 1;
    }
    return expect(
        LT_Symbol_package(LT_Symbol_from_value(value)) == LT_PACKAGE_KEYWORD,
        "nil current package keyword package"
    );
}

static int test_reader_read_stream_as_data_returns_all_objects(void){
    LT_Value value = read_all_data(
        "reader-data-package:alpha :keyword 42 reader-data-package:*dynamic*"
    );
    LT_Value cursor = value;
    LT_Value symbol;

    if (expect(LT_Pair_p(cursor), "read stream as data returns first pair")){
        return 1;
    }
    symbol = LT_car(cursor);
    if (expect(LT_Symbol_p(symbol), "read stream as data first object symbol")){
        return 1;
    }
    if (expect(
        strcmp(LT_Package_name(LT_Symbol_package(LT_Symbol_from_value(symbol))),
               "reader-data-package") == 0,
        "read stream as data first object package"
    )){
        return 1;
    }

    cursor = LT_cdr(cursor);
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(LT_car(cursor))) == LT_PACKAGE_KEYWORD,
        "read stream as data keeps keyword package"
    )){
        return 1;
    }

    cursor = LT_cdr(cursor);
    if (expect(
        LT_Value_is_fixnum(LT_car(cursor)) && LT_SmallInteger_value(LT_car(cursor)) == 42,
        "read stream as data reads numeric object"
    )){
        return 1;
    }

    cursor = LT_cdr(cursor);
    symbol = LT_car(cursor);
    if (expect(LT_Symbol_p(symbol), "read stream as data dynamic-looking symbol")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(symbol)), "*dynamic*") == 0,
        "read stream as data does not expand dynamic-looking symbol"
    )){
        return 1;
    }
    return expect(LT_cdr(cursor) == LT_NIL, "read stream as data list terminates");
}

static int test_reader_read_stream_as_data_rejects_unqualified_symbol(void){
    LT_Value value = read_all_data_catch_error("alpha");

    if (expect(LT_ReaderError_p(value), "read stream as data rejects unqualified symbol")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Unqualified symbol without current package") == 0,
        "read stream as data unqualified symbol error message"
    );
}

static int test_reader_read_stream_as_data_restores_state(void){
    LT_Package* package = LT_Package_new("reader-data-restore");
    LT_ReaderStream* stream = LT_ReaderStream_newForString("reader-data-restore:alpha");
    int failed = 0;

    LT_WITH_PACKAGE(package, {
        (void)LT_Reader_read_stream_as_data(stream);
        if (expect(
            LT_get_current_package() == package,
            "read stream as data restores current package"
        )){
            failed = 1;
        }
    });

    return failed;
}

static int test_symbol_print_omits_prefix_in_current_package(void){
    LT_Package* package = LT_Package_new("print-current");
    LT_Value symbol = LT_NIL;
    int failed = 0;

    LT_WITH_PACKAGE(package, {
        symbol = LT_Symbol_new("token");
        if (expect_symbol_print(
            symbol,
            "token",
            "symbol in current package prints without prefix"
        )){
            failed = 1;
        }
    });

    return failed;
}

static int test_symbol_print_keeps_prefix_without_current_package(void){
    LT_Package* package = LT_Package_new("print-nil-current");
    LT_Value symbol = LT_Symbol_new_in(package, "token");
    int failed = 0;

    LT_WITH_PACKAGE(NULL, {
        if (expect_symbol_print(
            symbol,
            "print-nil-current:token",
            "symbol prints qualified without current package"
        )){
            failed = 1;
        }
    });

    return failed;
}

static int test_keyword_print_unchanged_without_current_package(void){
    LT_Value symbol = LT_Symbol_new_in(LT_PACKAGE_KEYWORD, "token");
    int failed = 0;

    LT_WITH_PACKAGE(NULL, {
        if (expect_symbol_print(
            symbol,
            ":token",
            "keyword print unaffected without current package"
        )){
            failed = 1;
        }
    });

    return failed;
}

static int test_symbol_print_omits_prefix_from_used_package_without_conflict(void){
    LT_Package* current = LT_Package_new("print-used-current");
    LT_Package* imported = LT_Package_new("print-used-imported");
    LT_Value symbol = LT_NIL;
    int failed = 0;

    LT_WITH_PACKAGE(imported, {
        symbol = LT_Symbol_new("token");
    });
    LT_Package_use_package(current, imported, NULL);

    LT_WITH_PACKAGE(current, {
        if (expect_symbol_print(
            symbol,
            "token",
            "used package symbol without local conflict prints without prefix"
        )){
            failed = 1;
        }
    });

    return failed;
}

static int test_symbol_print_keeps_prefix_for_used_package_conflict(void){
    LT_Package* current = LT_Package_new("print-conflict-current");
    LT_Package* imported = LT_Package_new("print-conflict-imported");
    LT_Value imported_symbol = LT_NIL;
    int failed = 0;

    LT_WITH_PACKAGE(imported, {
        imported_symbol = LT_Symbol_new("token");
    });
    LT_WITH_PACKAGE(current, {
        (void)LT_Symbol_new("token");
    });
    LT_Package_use_package(current, imported, NULL);

    LT_WITH_PACKAGE(current, {
        if (expect_symbol_print(
            imported_symbol,
            "print-conflict-imported:token",
            "used package symbol with local conflict keeps prefix"
        )){
            failed = 1;
        }
    });

    return failed;
}

static int test_package_prefixed_symbol(void){
    LT_Value value = read_one("foo:bar");
    LT_Symbol* symbol = LT_Symbol_from_value(value);

    if (expect(LT_Symbol_p(value), "package-prefixed token is symbol")){
        return 1;
    }
    if (expect(strcmp(LT_Symbol_name(symbol), "bar") == 0, "prefixed symbol name")){
        return 1;
    }
    return expect(
        strcmp(LT_Package_name(LT_Symbol_package(symbol)), "foo") == 0,
        "prefixed symbol package"
    );
}

static int test_package_prefix_last_colon_split(void){
    LT_Value value = read_one("http://example.org:path:item");
    LT_Symbol* symbol = LT_Symbol_from_value(value);

    if (expect(
        strcmp(LT_Symbol_name(symbol), "item") == 0,
        "last-colon split symbol name"
    )){
        return 1;
    }
    return expect(
        strcmp(
            LT_Package_name(LT_Symbol_package(symbol)),
            "http://example.org:path"
        ) == 0,
        "last-colon split package name"
    );
}

static int test_keyword_prefix_symbol(void){
    LT_Value value = read_one(":foo:bar");
    LT_Symbol* symbol = LT_Symbol_from_value(value);

    if (expect(
        strcmp(LT_Package_name(LT_Symbol_package(symbol)), "keyword") == 0,
        "keyword package"
    )){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(symbol), "foo:bar") == 0,
        "keyword symbol keeps internal colons"
    );
}

static int test_bracket_unary_send_syntax(void){
    LT_Value value = read_one("[obj foo]");
    LT_Value tail;
    LT_Value selector;

    if (expect(LT_ImmutableList_p(value), "bracket unary expands to list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "send"
            ) == 0,
        "bracket unary send selector"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "bracket unary has receiver")){
        return 1;
    }
    selector = LT_car(LT_cdr(tail));
    if (expect(LT_Symbol_p(selector), "bracket unary keyword selector")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(selector)) == LT_PACKAGE_KEYWORD,
        "bracket unary selector package"
    )){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(selector)), "foo") == 0,
        "bracket unary selector name"
    );
}

static int test_bracket_keyword_send_syntax(void){
    LT_Value value = read_one("[obj token: bar token: baz]");
    LT_Value tail;
    LT_Value selector;
    LT_Value args;

    if (expect(LT_ImmutableList_p(value), "bracket keyword expands to list")){
        return 1;
    }
    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "bracket keyword has receiver")){
        return 1;
    }
    selector = LT_car(LT_cdr(tail));
    if (expect(LT_Symbol_p(selector), "bracket keyword selector symbol")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(selector)) == LT_PACKAGE_KEYWORD,
        "bracket keyword selector package"
    )){
        return 1;
    }
    if (expect(
        strcmp(
            LT_Symbol_name(LT_Symbol_from_value(selector)),
            "token:token:"
        ) == 0,
        "bracket keyword selector name"
    )){
        return 1;
    }

    args = LT_cdr(LT_cdr(tail));
    if (expect(LT_ImmutableList_p(args), "first keyword argument exists")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(args))), "bar") == 0,
        "first keyword argument"
    )){
        return 1;
    }
    args = LT_cdr(args);
    if (expect(LT_ImmutableList_p(args), "second keyword argument exists")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(args))), "baz") == 0,
        "second keyword argument"
    )){
        return 1;
    }
    return expect(LT_cdr(args) == LT_NIL, "keyword argument list end");
}

static int test_bracket_receiver_switch_syntax(void){
    static const struct {
        const char* source;
        const char* expected;
        const char* message;
    } cases[] = {
        {
            "[Foo new : bar]",
            "(send (send Foo :new) :bar)",
            "whitespace-delimited colon switches to the previous result"
        },
        {
            "[Foo new :bar]",
            "(send (send Foo :new) :bar)",
            "selector-leading colon switches to the previous result"
        },
        {
            "[Foo at: 1 :yourself]",
            "(send (send Foo :at: 1) :yourself)",
            "receiver switch follows a keyword send"
        },
        {
            "[Foo new :at: 1]",
            "(send (send Foo :new) :at: 1)",
            "selector-leading colon switches to a keyword send"
        },
        {
            "[Foo new : + 1 :print]",
            "(send (send (send Foo :new) :+ 1) :print)",
            "receiver switches can chain binary and unary sends"
        },
        {
            "[Foo at: :ready :yourself]",
            "(send (send Foo :at: :ready) :yourself)",
            "colon-prefixed keyword argument remains an argument"
        }
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++){
        char* printed = debug_string_for_value(read_one(cases[i].source));

        if (printed == NULL){
            return 1;
        }
        if (expect(strcmp(printed, cases[i].expected) == 0, cases[i].message)){
            free(printed);
            return 1;
        }
        free(printed);
    }
    return 0;
}

static int test_bracket_binary_send_syntax(void){
    LT_Value value = read_one("[obj + other]");
    LT_Value tail;
    LT_Value selector;
    LT_Value args;

    if (expect(LT_ImmutableList_p(value), "bracket binary expands to list")){
        return 1;
    }
    if (expect(
        LT_Symbol_p(LT_car(value))
            && strcmp(
                LT_Symbol_name(LT_Symbol_from_value(LT_car(value))),
                "send"
            ) == 0,
        "bracket binary has send head"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "bracket binary has receiver")){
        return 1;
    }
    selector = LT_car(LT_cdr(tail));
    if (expect(LT_Symbol_p(selector), "bracket binary selector symbol")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(selector)) == LT_PACKAGE_KEYWORD,
        "bracket binary selector package"
    )){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(selector)), "+") == 0,
        "bracket binary selector name"
    )){
        return 1;
    }

    args = LT_cdr(LT_cdr(tail));
    if (expect(LT_ImmutableList_p(args), "bracket binary has argument")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(args))), "other") == 0,
        "bracket binary argument value"
    )){
        return 1;
    }
    return expect(LT_cdr(args) == LT_NIL, "bracket binary argument list end");
}

static int test_bracket_binary_send_multi_char_selector(void){
    LT_Value value = read_one("[a == b]");
    LT_Value selector;

    if (expect(LT_ImmutableList_p(value), "bracket binary == expands to list")){
        return 1;
    }

    selector = LT_car(LT_cdr(LT_cdr(value)));
    if (expect(LT_Symbol_p(selector), "bracket binary == selector symbol")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(selector)) == LT_PACKAGE_KEYWORD,
        "bracket binary == selector package"
    )){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(selector)), "==") == 0,
        "bracket binary == selector name"
    );
}

static int test_bracket_binary_send_too_many_args_signals_error(void){
    LT_Value value = read_one_catch_error("[a + b c]");

    if (expect(LT_ReaderError_p(value), "binary send with extra token signals error")){
        return 1;
    }
    return expect(
        strcmp(
            condition_message_cstr(value),
            "Binary bracket send expects exactly one argument"
        ) == 0,
        "binary send extra arg error message"
    );
}

static int test_data_reader_disables_bracket_send_syntax(void){
    LT_Value value = read_one_data_catch_error("[obj foo]");

    if (expect(LT_ReaderError_p(value), "data reader bracket form signals error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Unexpected '['") == 0,
        "data reader bracket form is not send syntax"
    );
}

static int test_slot_accessor_syntax(void){
    LT_Value value = read_one(".slot");
    LT_Value tail;

    if (expect(LT_ImmutableList_p(value), "slot accessor expands to list")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(value))), "%self-slot") == 0,
        "slot accessor operator"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "slot accessor has symbol argument")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(tail))), "slot") == 0,
        "slot accessor symbol"
    )){
        return 1;
    }
    return expect(LT_cdr(tail) == LT_NIL, "slot accessor arg list end");
}

static int expect_symbol_named(LT_Value value, const char* name, const char* message){
    if (expect(LT_Symbol_p(value), message)){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), name) == 0,
        message
    );
}

static int test_dot_dot_symbols_do_not_expand_slot_accessor(void){
    if (expect_symbol_named(read_one(".."), "..", "double-dot token is symbol")){
        return 1;
    }
    if (expect_symbol_named(read_one("..."), "...", "all-dot token is symbol")){
        return 1;
    }
    return expect_symbol_named(
        read_one("..slot"),
        "..slot",
        "two-dot-prefixed token is symbol"
    );
}

static int test_data_reader_disables_slot_accessor_syntax(void){
    LT_Value value = read_one_data(".slot");

    if (expect(LT_Symbol_p(value), "data reader .slot is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), ".slot") == 0,
        "data reader .slot keeps symbol name"
    );
}

static int test_data_reader_disables_dynamic_variable_expansion(void){
    LT_Value value = read_one_data("*dynamic*");

    if (expect(LT_Symbol_p(value), "data reader dynamic variable is symbol")){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(value)), "*dynamic*") == 0,
        "data reader dynamic variable keeps symbol name"
    );
}

static int test_reader_clone_copies_flags(void){
    LT_Reader* reader = LT_Reader_new(LT_NIL);
    LT_Reader* clone;

    LT_Reader_setFlags(reader, LT_READER_FLAG_DATA);
    clone = LT_Reader_clone(reader);
    return expect(
        LT_Reader_flags(clone) == LT_READER_FLAG_DATA,
        "reader clone copies flags"
    );
}

static int test_dot_prefixed_tokens_inside_list(void){
    LT_Value value = read_one("(.slot .123)");
    LT_Value tail;
    LT_Value first;
    LT_Value second;

    if (expect(LT_ImmutableList_p(value), "dot-prefixed list returns immutable list")){
        return 1;
    }

    first = LT_car(value);
    if (expect(LT_ImmutableList_p(first), "dot-prefixed .slot expands in list")){
        return 1;
    }
    if (expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(LT_car(first))), "%self-slot") == 0,
        "dot-prefixed .slot operator in list"
    )){
        return 1;
    }

    tail = LT_cdr(value);
    if (expect(LT_ImmutableList_p(tail), "dot-prefixed second element exists")){
        return 1;
    }
    second = LT_car(tail);
    if (expect(LT_Float_p(second), "dot-prefixed .123 remains float in list")){
        return 1;
    }
    if (expect(
        LT_Float_value(second) == 0.123,
        "dot-prefixed .123 float value in list"
    )){
        return 1;
    }
    return expect(LT_cdr(tail) == LT_NIL, "dot-prefixed list terminates");
}

static int test_bare_dot_top_level_signals_error(void){
    LT_Value value = read_one_catch_error(".");

    if (expect(
        value_is_instance_of(value, &LT_Error_class),
        "bare dot signals error"
    )){
        return 1;
    }
    if (expect(LT_ReaderError_p(value), "bare dot signals reader error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Unexpected dot") == 0,
        "bare dot top-level error message"
    );
}

static int test_incomplete_input_signals_specific_syntax_error(void){
    LT_Value value = read_one_catch_error("(a\n  (");

    if (expect(
        LT_IncompleteInputSyntaxError_p(value),
        "incomplete input signals incomplete syntax error"
    )){
        return 1;
    }
    if (expect(
        value_is_instance_of(value, &LT_ReaderError_class),
        "incomplete input is reader error"
    )){
        return 1;
    }
    if (expect(
        value_is_instance_of(value, &LT_Error_class),
        "incomplete input is error condition"
    )){
        return 1;
    }
    if (expect(
        strcmp(condition_message_cstr(value), "Unterminated list") == 0,
        "incomplete input message"
    )){
        return 1;
    }
    if (expect(slot_fixnum_cstr(value, "line") == 2, "incomplete input line")){
        return 1;
    }
    if (expect(slot_fixnum_cstr(value, "column") == 3, "incomplete input column")){
        return 1;
    }
    return expect(
        slot_fixnum_cstr(value, "nesting-depth") == 2,
        "incomplete input nesting depth"
    );
}

static int test_reader_tracks_line_column_and_nesting_depth(void){
    LT_Reader* reader = LT_Reader_new(LT_NIL);
    LT_ReaderStream* stream = LT_ReaderStream_newForString("(a\n  (b))");
    LT_Value value = LT_Reader_readObject(reader, stream);

    if (expect(LT_ImmutableList_p(value), "tracked reader still returns parsed object")){
        return 1;
    }
    if (expect(slot_fixnum_cstr((LT_Value)(uintptr_t)reader, "line") == 2, "reader line")){
        return 1;
    }
    if (expect(
        slot_fixnum_cstr((LT_Value)(uintptr_t)reader, "column") == 6,
        "reader column"
    )){
        return 1;
    }
    return expect(
        slot_fixnum_cstr((LT_Value)(uintptr_t)reader, "nesting-depth") == 0,
        "reader nesting depth"
    );
}

static int test_reader_attaches_source_metadata_to_lists(void){
    LT_Value value = read_one_with_source_file("(a b)", "fixtures/test.lt");
    LT_Value source_location;
    LT_Value source_file;

    if (expect(LT_ImmutableList_p(value), "metadata test returns immutable list")){
        return 1;
    }
    source_location = LT_ImmutableList_source_location(value);
    if (expect(LT_SourceLocation_p(source_location), "reader attaches source location")){
        return 1;
    }
    if (expect(LT_SourceLocation_line(source_location) == 0u, "reader source location line")){
        return 1;
    }
    if (expect(LT_SourceLocation_column(source_location) == 0u, "reader source location column")){
        return 1;
    }
    source_file = LT_ImmutableList_source_file(value);
    if (expect(LT_String_p(source_file), "reader attaches source file")){
        return 1;
    }
    return expect(
        strcmp(LT_String_value_cstr(LT_String_from_value(source_file)), "fixtures/test.lt") == 0,
        "reader source file value"
    );
}

static int test_vector_literal_empty(void){
    LT_Value value = read_one("#()");
    LT_Vector* vector;

    if (expect(LT_Value_class(value) == &LT_Vector_class, "empty vector class")){
        return 1;
    }
    vector = LT_Vector_from_value(value);
    return expect(LT_Vector_length(vector) == 0, "empty vector length");
}

static int test_vector_literal_values(void){
    LT_Value value = read_one("#(alpha 42 :beta)");
    LT_Vector* vector;
    LT_Value item;

    if (expect(LT_Value_class(value) == &LT_Vector_class, "vector class")){
        return 1;
    }
    vector = LT_Vector_from_value(value);
    if (expect(LT_Vector_length(vector) == 3, "vector length")){
        return 1;
    }

    item = LT_Vector_at(vector, 0);
    if (expect(
        LT_Symbol_p(item)
            && strcmp(LT_Symbol_name(LT_Symbol_from_value(item)), "alpha") == 0,
        "vector first item"
    )){
        return 1;
    }

    item = LT_Vector_at(vector, 1);
    if (expect(
        LT_Value_is_fixnum(item) && LT_SmallInteger_value(item) == 42,
        "vector second item"
    )){
        return 1;
    }

    item = LT_Vector_at(vector, 2);
    if (expect(LT_Symbol_p(item), "vector third item symbol")){
        return 1;
    }
    if (expect(
        LT_Symbol_package(LT_Symbol_from_value(item)) == LT_PACKAGE_KEYWORD,
        "vector third item keyword package"
    )){
        return 1;
    }
    return expect(
        strcmp(LT_Symbol_name(LT_Symbol_from_value(item)), "beta") == 0,
        "vector third item keyword name"
    );
}

static int test_bytevector_literal_empty(void){
    LT_Value value = read_one("#u8()");
    LT_ByteVector* bytevector;

    if (expect(LT_Value_class(value) == &LT_ByteVector_class, "empty bytevector class")){
        return 1;
    }
    bytevector = LT_ByteVector_from_value(value);
    return expect(LT_ByteVector_length(bytevector) == 0, "empty bytevector length");
}

static int test_bytevector_literal_values(void){
    LT_Value value = read_one("#u8(65 200 255)");
    LT_ByteVector* bytevector;

    if (expect(LT_Value_class(value) == &LT_ByteVector_class, "bytevector class")){
        return 1;
    }
    bytevector = LT_ByteVector_from_value(value);
    if (expect(LT_ByteVector_length(bytevector) == 3, "bytevector length")){
        return 1;
    }
    if (expect(LT_ByteVector_at(bytevector, 0) == 65, "bytevector first byte")){
        return 1;
    }
    if (expect(LT_ByteVector_at(bytevector, 1) == 200, "bytevector second byte")){
        return 1;
    }
    return expect(LT_ByteVector_at(bytevector, 2) == 255, "bytevector third byte");
}

static int test_bytevector_literal_rejects_out_of_range_byte(void){
    LT_Value value = read_one_catch_error("#u8(256)");

    if (expect(LT_ReaderError_p(value), "bytevector out-of-range byte signals reader error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "#u8 byte value out of range") == 0,
        "bytevector out-of-range byte message"
    );
}

static int test_bytevector_string_literal_ascii(void){
    LT_Value value = read_one("#\"A\\nZ\"");
    LT_ByteVector* bytevector;

    if (expect(LT_Value_class(value) == &LT_ByteVector_class, "bytevector string class")){
        return 1;
    }
    bytevector = LT_ByteVector_from_value(value);
    if (expect(LT_ByteVector_length(bytevector) == 3, "bytevector string length")){
        return 1;
    }
    if (expect(LT_ByteVector_at(bytevector, 0) == 'A', "bytevector string first byte")){
        return 1;
    }
    if (expect(LT_ByteVector_at(bytevector, 1) == '\n', "bytevector string escaped byte")){
        return 1;
    }
    return expect(LT_ByteVector_at(bytevector, 2) == 'Z', "bytevector string last byte");
}

static int test_bytevector_string_literal_common_escapes(void){
    LT_Value value = read_one("#\"\\a\\b\\f\\n\\r\\t\\v\\\\\\'\\\"\\?\\101\\xFF\\u0042\\U000043\"");
    LT_ByteVector* bytevector;
    const uint8_t expected[] = {
        '\a', '\b', '\f', '\n', '\r', '\t', '\v',
        '\\', '\'', '"', '?', 'A', 255, 'B', 'C'
    };
    size_t i;

    if (expect(LT_Value_class(value) == &LT_ByteVector_class, "bytevector escapes class")){
        return 1;
    }
    bytevector = LT_ByteVector_from_value(value);
    if (expect(
        LT_ByteVector_length(bytevector) == sizeof(expected),
        "bytevector common escape length"
    )){
        return 1;
    }
    for (i = 0; i < sizeof(expected); i++){
        if (expect(
            LT_ByteVector_at(bytevector, i) == expected[i],
            "bytevector common escape byte"
        )){
            return 1;
        }
    }
    return 0;
}

static int test_bytevector_hex_escape_is_two_digits(void){
    LT_Value value = read_one("#\"\\xFFB\"");
    LT_ByteVector* bytevector;

    if (expect(LT_Value_class(value) == &LT_ByteVector_class, "bytevector fixed hex class")){
        return 1;
    }
    bytevector = LT_ByteVector_from_value(value);
    if (expect(LT_ByteVector_length(bytevector) == 2, "bytevector fixed hex length")){
        return 1;
    }
    if (expect(LT_ByteVector_at(bytevector, 0) == 255, "bytevector fixed hex byte")){
        return 1;
    }
    return expect(LT_ByteVector_at(bytevector, 1) == 'B', "bytevector fixed hex following byte");
}

static int test_bytevector_unicode_escape_rejects_non_ascii(void){
    LT_Value value = read_one_catch_error("#\"\\u03BB\"");

    if (expect(LT_ReaderError_p(value), "bytevector unicode non-ascii signals reader error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Bytevector string literal expects ASCII bytes") == 0,
        "bytevector unicode non-ascii message"
    );
}

static int test_bytevector_string_literal_rejects_non_ascii(void){
    LT_Value value = read_one_catch_error("#\"λ\"");

    if (expect(LT_ReaderError_p(value), "bytevector string non-ascii signals reader error")){
        return 1;
    }
    return expect(
        strcmp(condition_message_cstr(value), "Bytevector string literal expects ASCII bytes") == 0,
        "bytevector string non-ascii message"
    );
}

static int test_bytevector_prints_readable_byte_string(void){
    LT_Value value = read_one("#\"\\a\\b\\f\\n\\r\\t\\v\\\\\\\"A\\x00\\xFF\"");
    char* printed = debug_string_for_value(value);
    LT_Value reparsed;

    if (printed == NULL){
        return 1;
    }
    if (expect(
        strcmp(printed, "#\"\\a\\b\\f\\n\\r\\t\\v\\\\\\\"A\\x00\\xff\"") == 0,
        "bytevector prints as escaped byte string"
    )){
        free(printed);
        return 1;
    }

    reparsed = read_one(printed);
    free(printed);
    return expect(
        LT_Value_equal_p(value, reparsed),
        "printed bytevector reads back equal"
    );
}

int main(void){
    int failures = 0;

    LT_INIT();
    LT__reader_error_tag = LT_Symbol_new("reader-test-error");

    failures += test_symbol();
    failures += test_string();
    failures += test_string_common_escapes();
    failures += test_string_hex_escape_is_codepoint();
    failures += test_string_hex_escape_is_two_digits();
    failures += test_nil_list();
    failures += test_proper_list();
    failures += test_dotted_pair();
    failures += test_comment_and_whitespace();
    failures += test_fixnum_literal();
    failures += test_negative_fixnum_literal();
    failures += test_float_literal();
    failures += test_big_integer_literal();
    failures += test_fraction_literal();
    failures += test_fraction_canonicalizes_to_small_integer();
    failures += test_symbol_not_number();
    failures += test_symbol_backslash_escape_allows_delimiters();
    failures += test_symbol_backslash_escape_allows_pipe_and_backslash();
    failures += test_symbol_bar_quote_allows_delimiters();
    failures += test_symbol_bar_quote_preserves_quoted_colon_in_name();
    failures += test_symbol_backslash_escape_preserves_colon_in_name();
    failures += test_quoted_dot_reads_as_symbol();
    failures += test_escaped_dot_prefixed_symbol_does_not_expand_slot_accessor();
    failures += test_dynamic_variable_symbol_expands_to_dynamic_ref();
    failures += test_package_prefixed_dynamic_variable_symbol_uses_local_part();
    failures += test_quoted_dynamic_variable_symbol_does_not_expand();
    failures += test_single_star_symbol_does_not_expand_to_dynamic_ref();
    failures += test_dispatch_boolean_true();
    failures += test_dispatch_pathname_literal();
    failures += test_dispatch_boolean_false();
    failures += test_dispatch_nil();
    failures += test_dispatch_nil_short();
    failures += test_dispatch_character_single();
    failures += test_dispatch_character_named();
    failures += test_dispatch_character_control_names();
    failures += test_dispatch_character_unicode();
    failures += test_dispatch_character_delimiter_literals();
    failures += test_dispatch_character_utf8_single_literal();
    failures += test_dispatch_character_literal_requires_separator();
    failures += test_dispatch_character_literal_rejects_whitespace();
    failures += test_dispatch_bang_comment();
    failures += test_dispatch_binary_number();
    failures += test_dispatch_binary_number_requires_token();
    failures += test_dispatch_octal_number();
    failures += test_dispatch_hex_fraction();
    failures += test_dispatch_explicit_radix_number();
    failures += test_radix_prefixed_number_literals();
    failures += test_invalid_radix_prefixes_stay_symbols();
    failures += test_special_float_literals();
    failures += test_nonfinite_float_prints_readable_literal();
    failures += test_dispatch_argument_rejected_for_non_argument_macro();
    failures += test_rectangular_complex_literal();
    failures += test_pure_imaginary_complex_literal();
    failures += test_polar_complex_literal();
    failures += test_dispatch_complex_literal();
    failures += test_dictionary_dispatch_literal();
    failures += test_dictionary_dispatch_literal_rejects_odd_forms();
    failures += test_immutable_dictionary_prints_readable_dispatch_literal();
    failures += test_quote_syntax();
    failures += test_quasiquote_syntax();
    failures += test_unquote_syntax();
    failures += test_unquote_splicing_syntax();
    failures += test_quote_syntax_in_user_package_uses_listtalk_quote();
    failures += test_closure_syntax_empty();
    failures += test_closure_syntax_values();
    failures += test_closure_syntax_in_user_package_uses_implementation_closure();
    failures += test_symbol_package_interning();
    failures += test_reader_uses_thread_local_current_package();
    failures += test_reader_rejects_unqualified_symbol_without_current_package();
    failures += test_reader_accepts_fully_qualified_symbol_without_current_package();
    failures += test_reader_accepts_keyword_without_current_package();
    failures += test_reader_read_stream_as_data_returns_all_objects();
    failures += test_reader_read_stream_as_data_rejects_unqualified_symbol();
    failures += test_reader_read_stream_as_data_restores_state();
    failures += test_symbol_print_omits_prefix_in_current_package();
    failures += test_symbol_print_keeps_prefix_without_current_package();
    failures += test_keyword_print_unchanged_without_current_package();
    failures += test_symbol_print_omits_prefix_from_used_package_without_conflict();
    failures += test_symbol_print_keeps_prefix_for_used_package_conflict();
    failures += test_package_prefixed_symbol();
    failures += test_package_prefix_last_colon_split();
    failures += test_keyword_prefix_symbol();
    failures += test_bracket_unary_send_syntax();
    failures += test_bracket_keyword_send_syntax();
    failures += test_bracket_receiver_switch_syntax();
    failures += test_bracket_binary_send_syntax();
    failures += test_bracket_binary_send_multi_char_selector();
    failures += test_bracket_binary_send_too_many_args_signals_error();
    failures += test_data_reader_disables_bracket_send_syntax();
    failures += test_slot_accessor_syntax();
    failures += test_dot_dot_symbols_do_not_expand_slot_accessor();
    failures += test_data_reader_disables_slot_accessor_syntax();
    failures += test_data_reader_disables_dynamic_variable_expansion();
    failures += test_reader_clone_copies_flags();
    failures += test_dot_prefixed_tokens_inside_list();
    failures += test_bare_dot_top_level_signals_error();
    failures += test_incomplete_input_signals_specific_syntax_error();
    failures += test_reader_tracks_line_column_and_nesting_depth();
    failures += test_reader_attaches_source_metadata_to_lists();
    failures += test_vector_literal_empty();
    failures += test_vector_literal_values();
    failures += test_bytevector_literal_empty();
    failures += test_bytevector_literal_values();
    failures += test_bytevector_literal_rejects_out_of_range_byte();
    failures += test_bytevector_string_literal_ascii();
    failures += test_bytevector_string_literal_common_escapes();
    failures += test_bytevector_hex_escape_is_two_digits();
    failures += test_bytevector_unicode_escape_rejects_non_ascii();
    failures += test_bytevector_string_literal_rejects_non_ascii();
    failures += test_bytevector_prints_readable_byte_string();

    if (failures == 0){
        puts("reader tests passed");
        return 0;
    }

    fprintf(stderr, "%d reader test(s) failed\n", failures);
    return 1;
}
