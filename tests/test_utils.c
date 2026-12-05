/* Tests for utils.c. #include's the module directly to also reach its
 * static helpers (needs_escaping, convert_hex); utils.o is excluded from
 * this binary's link (see Makefile). */

#include "../utils.c"

#include "test.h"

TEST(url_escape_returns_input_when_nothing_to_escape)
{
    const char *in = "plain-file_09.mp4~";
    const char *out = url_escape(in);
    ASSERT_PTR_EQ(out, in);
}

TEST(url_escape_percent_encodes_special_chars)
{
    /* '/' and '.' are in the unescaped range ('-'..'9'), only the space is
     * escaped here, see the allowed-chars comment above needs_escaping(). */
    const char *out = url_escape("a b/c");
    ASSERT_STR_EQ(out, "a%20b/c");
    free((void *)out);
}

TEST(sanitise_path_collapses_dot_dot)
{
    char path[] = "a/b/../c";
    int ok = sanitise_path(path);
    ASSERT_TRUE(ok);
    ASSERT_STR_EQ(path, "a/c");
}

TEST(sanitise_path_rejects_escape_above_root)
{
    char path[] = "../a";
    int ok = sanitise_path(path);
    ASSERT_TRUE(!ok);
}

TEST(path_has_hidden_component_detects_dot_and_dollar_names)
{
    ASSERT_INT_EQ(path_has_hidden_component("a/b.mkv"), 0);
    ASSERT_INT_EQ(path_has_hidden_component("a.b/c.mkv"), 0);
    ASSERT_INT_EQ(path_has_hidden_component(""), 0);
    ASSERT_INT_EQ(path_has_hidden_component(".a/b.mkv"), 1);
    ASSERT_INT_EQ(path_has_hidden_component("a/.b.mkv"), 1);
    ASSERT_INT_EQ(path_has_hidden_component("a/$b/c.mkv"), 1);
    ASSERT_INT_EQ(path_has_hidden_component("a/b/.c"), 1);
}

TEST(is_hidden_name_follows_the_listing_rule)
{
    ASSERT_INT_EQ(is_hidden_name(".git"), 1);
    ASSERT_INT_EQ(is_hidden_name("$RECYCLE.BIN"), 1);
    ASSERT_INT_EQ(is_hidden_name("movie.mkv"), 0);
    ASSERT_INT_EQ(is_hidden_name(""), 0);
}

TEST(random_bytes_fills_the_buffer_and_differs_between_calls)
{
    unsigned char a[32] = { 0 }, b[32] = { 0 };

    ASSERT_INT_EQ(random_bytes(a, sizeof(a)), 0);
    ASSERT_INT_EQ(random_bytes(b, sizeof(b)), 0);

    ASSERT_TRUE(memcmp(a, b, sizeof(a)) != 0);
    unsigned char zero[32] = { 0 };
    ASSERT_TRUE(memcmp(a, zero, sizeof(a)) != 0);
}
