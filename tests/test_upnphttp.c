/* Tests for upnphttp.c's request parsing: the Host header check (anti DNS
 * rebinding), other parse_http_header() cases and get_srt_path().
 * upnphttp.o is excluded from this binary's link (line reading is tested in
 * test_httpbuf.c).
 *
 * parse_http_header()/get_srt_path() are internal (static) helpers, reached
 * only via "#include ../upnphttp.c".
 */

#include "../upnphttp.c"

#include "test.h"
#include "helpers.h"

static struct upnphttp new_h(void)
{
    struct upnphttp h;
    memset(&h, 0, sizeof(h));
    strcpy(h.iface_ip, "127.0.0.1");
    return h;
}

/* ---- Host header: anti DNS-rebinding check (upnphttp.c:224-252) -------
 * get_interface_ip_str(-1) is "127.0.0.1" and the stubbed listening_port
 * (tests/support/stubs.c) is 2800, so the expected Host value is
 * "127.0.0.1:2800" unless a test overrides listening_port itself. */

TEST(host_header_exact_match_is_accepted)
{
    struct upnphttp h = new_h();
    char value[] = "127.0.0.1:2800";

    parse_http_header(&h, "Host", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_HOST);
}

TEST(host_header_rejects_prefix_match)
{
    /* regression test: the Host check must compare the exact value, not
     * just a prefix (README "Modifications": this was the actual bug). */
    struct upnphttp h = new_h();
    char value[] = "127.0.0.1:2800.evil.com";

    parse_http_header(&h, "Host", value, (int)strlen(value));

    ASSERT_TRUE(!(h.reqflags & FLAG_HOST));
}

TEST(host_header_rejects_wrong_port)
{
    struct upnphttp h = new_h();
    char value[] = "127.0.0.1:9999";

    parse_http_header(&h, "Host", value, (int)strlen(value));

    ASSERT_TRUE(!(h.reqflags & FLAG_HOST));
}

TEST(host_header_port_80_has_no_port_suffix)
{
    struct upnphttp h = new_h();
    char value[] = "127.0.0.1";
    int saved = listening_port;
    listening_port = 80;

    parse_http_header(&h, "Host", value, (int)strlen(value));

    listening_port = saved;
    ASSERT_TRUE(h.reqflags & FLAG_HOST);
}

TEST(host_header_accepts_trailing_whitespace_after_exact_match)
{
    struct upnphttp h = new_h();
    char value[] = "127.0.0.1:2800 ";   /* trailing space included in len */

    parse_http_header(&h, "Host", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_HOST);
}

TEST(host_header_accepts_trailing_tab_or_cr)
{
    struct upnphttp h1 = new_h();
    char v1[] = "127.0.0.1:2800\t";
    parse_http_header(&h1, "Host", v1, (int)strlen(v1));
    ASSERT_TRUE(h1.reqflags & FLAG_HOST);

    struct upnphttp h2 = new_h();
    char v2[] = "127.0.0.1:2800\r";
    parse_http_header(&h2, "Host", v2, (int)strlen(v2));
    ASSERT_TRUE(h2.reqflags & FLAG_HOST);
}

TEST(host_header_name_is_case_insensitive)
{
    struct upnphttp h = new_h();
    char value[] = "127.0.0.1:2800";

    parse_http_header(&h, "HOST", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_HOST);
}

/* ---- other headers ----------------------------------------------------- */

TEST(content_length_negative_is_reset_to_zero)
{
    struct upnphttp h = new_h();
    char value[] = "-5";

    parse_http_header(&h, "Content-Length", value, (int)strlen(value));

    ASSERT_INT_EQ(h.data_len, 0);
}

TEST(range_header_start_and_end)
{
    struct upnphttp h = new_h();
    char value[] = "bytes=100-200";

    parse_http_header(&h, "Range", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_RANGE);
    ASSERT_INT_EQ(h.req_range_start, 100);
    ASSERT_INT_EQ(h.req_range_end, 200);
}

TEST(range_header_open_ended)
{
    struct upnphttp h = new_h();
    char value[] = "bytes=100-";

    parse_http_header(&h, "Range", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_RANGE);
    ASSERT_INT_EQ(h.req_range_start, 100);
    ASSERT_INT_EQ(h.req_range_end, 0);
}

TEST(range_header_without_a_dash_has_no_end)
{
    struct upnphttp h = new_h();
    char value[] = "bytes=10x20";

    parse_http_header(&h, "Range", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_RANGE);
    ASSERT_INT_EQ(h.req_range_start, 10);
    ASSERT_INT_EQ(h.req_range_end, 0);
}

TEST(range_header_suffix_form_is_a_negative_start)
{
    struct upnphttp h = new_h();
    char value[] = "bytes=-500";

    parse_http_header(&h, "Range", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_RANGE);
    ASSERT_INT_EQ(h.req_range_start, -500);
}

TEST(range_header_without_bytes_prefix_is_ignored)
{
    struct upnphttp h = new_h();
    char value[] = "100-200";

    parse_http_header(&h, "Range", value, (int)strlen(value));

    ASSERT_TRUE(!(h.reqflags & FLAG_RANGE));
}

TEST(timeout_header_parses_seconds)
{
    struct upnphttp h = new_h();
    char value[] = "Second-300";

    parse_http_header(&h, "Timeout", value, (int)strlen(value));

    ASSERT_INT_EQ(h.req_timeout, 300);
}

TEST(header_names_are_compared_whole_not_by_prefix)
{
    struct upnphttp h = new_h();
    char nt[] = "upnp:event";
    char timeout[] = "Second-300";
    char range[] = "bytes=10-20";

    parse_http_header(&h, "NTX", nt, (int)strlen(nt));
    parse_http_header(&h, "NTS", nt, (int)strlen(nt));
    parse_http_header(&h, "TimeoutX", timeout, (int)strlen(timeout));
    parse_http_header(&h, "RangeX", range, (int)strlen(range));

    ASSERT_TRUE(h.req_nt == NULL);
    ASSERT_INT_EQ(h.req_timeout, 0);
    ASSERT_TRUE(!(h.reqflags & FLAG_RANGE));

    parse_http_header(&h, "nt", nt, (int)strlen(nt));
    ASSERT_TRUE(h.req_nt != NULL);
    free(h.req_nt);
}

TEST(soap_action_browse)
{
    struct upnphttp h = new_h();
    char value[] = "urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"";

    parse_http_header(&h, "SOAPAction", value, (int)strlen(value));

    ASSERT_TRUE(h.req_soap_action == browse_content_directory);
}

TEST(soap_action_search_is_unsupported)
{
    struct upnphttp h = new_h();
    char value[] = "urn:schemas-upnp-org:service:ContentDirectory:1#Search\"";

    parse_http_header(&h, "SOAPAction", value, (int)strlen(value));

    ASSERT_TRUE(h.req_soap_action == unsupported_soap_action);
}

TEST(soap_action_unknown_is_invalid)
{
    struct upnphttp h = new_h();
    char value[] = "urn:schemas-upnp-org:service:ContentDirectory:1#Frobnicate\"";

    parse_http_header(&h, "SOAPAction", value, (int)strlen(value));

    ASSERT_TRUE(h.req_soap_action == invalid_soap_action);
}

TEST(soap_action_get_protocol_info)
{
    struct upnphttp h = new_h();
    char value[] = "urn:schemas-upnp-org:service:ConnectionManager:1#GetProtocolInfo\"";

    parse_http_header(&h, "SOAPAction", value, (int)strlen(value));

    ASSERT_TRUE(h.req_soap_action == get_protocol_info);
}

TEST(callback_header_strips_angle_brackets)
{
    struct upnphttp h = new_h();
    char value[] = "<http://x/y>";

    parse_http_header(&h, "Callback", value, (int)strlen(value));

    ASSERT_STR_EQ(h.req_callback, "http://x/y");
    free(h.req_callback);
}

TEST(transfer_encoding_chunked_is_case_insensitive)
{
    struct upnphttp h = new_h();
    char value[] = "CHUNKED";

    parse_http_header(&h, "Transfer-Encoding", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_CHUNKED);
}

TEST(transfer_mode_streaming)
{
    struct upnphttp h = new_h();
    char value[] = "Streaming";

    parse_http_header(&h, "transferMode.dlna.org", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_XFERSTREAMING);
}

TEST(transfer_mode_interactive)
{
    struct upnphttp h = new_h();
    char value[] = "Interactive";

    parse_http_header(&h, "transferMode.dlna.org", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_XFERINTERACTIVE);
}

TEST(get_content_features_other_than_1_is_invalid)
{
    struct upnphttp h = new_h();
    char value[] = "0";

    parse_http_header(&h, "getcontentFeatures.dlna.org", value, (int)strlen(value));

    ASSERT_TRUE(h.reqflags & FLAG_INVALID_REQ);
}

TEST(get_content_features_1_is_valid)
{
    struct upnphttp h = new_h();
    char value[] = "1";

    parse_http_header(&h, "getcontentFeatures.dlna.org", value, (int)strlen(value));

    ASSERT_TRUE(!(h.reqflags & FLAG_INVALID_REQ));
}

/* ---- get_srt_path -------------------------------------------------------
 * Bounded to the last 7 bytes of the path (upnphttp.c:689-706); unlike
 * mime.c's get_mime_type() this never looks before the start of the
 * string, so short inputs are safe here. */

TEST(get_srt_path_replaces_extension)
{
    char *p = get_srt_path("a/b/film.mkv");
    ASSERT_NOT_NULL(p);
    ASSERT_STR_EQ(p, "a/b/film.srt");
    free(p);
}

TEST(get_srt_path_no_extension_returns_null)
{
    ASSERT_NULL(get_srt_path("noext"));
}

TEST(get_srt_path_slash_before_dot_returns_null)
{
    /* the dot belongs to a parent directory name, not the filename */
    ASSERT_NULL(get_srt_path("dir.d/file"));
}

TEST(get_srt_path_extension_longer_than_window_returns_null)
{
    ASSERT_NULL(get_srt_path("movie.toolongext"));
}

/* ---- whole requests: process_upnphttp_http_query() over a socketpair ----
 * The request is written (and the write side shut down) before the call, so
 * the function runs in this thread and closes its end; the answer is read
 * from the other end until EOF. */

#include <arpa/inet.h>
#include <sys/socket.h>

static char reply[4096];

static const char *run_request(const char *request, size_t len)
{
    int sv[2];
    ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    ASSERT_INT_EQ((int)write(sv[0], request, len), (int)len);
    shutdown(sv[0], SHUT_WR);

    struct in_addr client;
    inet_pton(AF_INET, "127.0.0.1", &client);
    process_upnphttp_http_query(sv[1], "127.0.0.1", client);

    size_t got = 0;
    ssize_t n;
    while (got < sizeof(reply) - 1 && (n = read(sv[0], reply + got, sizeof(reply) - 1 - got)) > 0)
        got += (size_t)n;
    reply[got] = '\0';
    close(sv[0]);
    return reply;
}

static void init_threads_once(void)
{
    static int done = 0;
    if (!done)
    {
        init_threads();
        done = 1;
    }
}

TEST(request_line_shorter_than_the_protocol_suffix_is_refused_cleanly)
{
    /* used to read buf[len - 9] before the start of the buffer */
    const char req[] = "GET /\r\n\r\n";
    ASSERT_STR_CONTAINS(run_request(req, sizeof(req) - 1), "HTTP/1.1 501");

    const char req2[] = "GET \r\n\r\n";
    ASSERT_STR_CONTAINS(run_request(req2, sizeof(req2) - 1), "HTTP/1.1 501");
}

/* a request for an unknown path, with n extra header lines (Host included) */
static const char *request_with_headers(int total_headers, const char *line, int end)
{
    static char req[4096];
    int n = snprintf(req, sizeof(req), "GET /nothing HTTP/1.1\r\nHost: 127.0.0.1:2800\r\n");
    for (int i = 1; i < total_headers; i++)
        n += snprintf(req + n, sizeof(req) - n, "%s", line);
    if (end)
        n += snprintf(req + n, sizeof(req) - n, "\r\n");
    return run_request(req, (size_t)n);
}

TEST(twenty_header_lines_are_accepted)
{
    ASSERT_STR_CONTAINS(request_with_headers(20, "X-A: 1\r\n", 1), "HTTP/1.1 404");
}

TEST(twenty_one_header_lines_are_refused)
{
    ASSERT_STR_CONTAINS(request_with_headers(21, "X-A: 1\r\n", 1), "HTTP/1.1 400");
}

TEST(lines_that_are_not_headers_count_too)
{
    /* no colon, or leading space: they used to be skipped without limit */
    ASSERT_STR_CONTAINS(request_with_headers(30, "nocolon\r\n", 1), "HTTP/1.1 400");
    ASSERT_STR_CONTAINS(request_with_headers(30, " leading\r\n", 1), "HTTP/1.1 400");
    ASSERT_STR_CONTAINS(request_with_headers(30, ":x\r\n", 1), "HTTP/1.1 400");
}

TEST(header_with_a_lone_newline_is_refused)
{
    const char req[] = "SUBSCRIBE /evt/ContentDir HTTP/1.1\r\nHost: 127.0.0.1:2800\r\n"
                       "Callback: <http://127.0.0.1/x HTTP/1.0\nX-Inject: 1>\r\n\r\n";
    ASSERT_STR_CONTAINS(run_request(req, sizeof(req) - 1), "HTTP/1.1 400");
}

static void ensure_media_dir(void)
{
    static int done = 0;
    if (!done)
    {
        media_dir = safe_strdup(test_media_root());
        done = 1;
    }
}

static const char *get_media_item(const char *path)
{
    char req[512];
    int n = snprintf(req, sizeof(req),
                     "GET /MediaItems/%s HTTP/1.1\r\nHost: 127.0.0.1:2800\r\n\r\n", path);
    return run_request(req, (size_t)n);
}

TEST(hidden_files_and_folders_are_not_served)
{
    ensure_media_dir();
    init_threads_once();
    test_mkpath("pub");
    test_mkpath(".cache");
    test_mkpath("$x");
    test_mkfile("pub/a.mkv", 10);
    test_mkfile("pub/.b.mkv", 10);
    test_mkfile(".cache/a.mkv", 10);
    test_mkfile("$x/a.mkv", 10);

    ASSERT_STR_CONTAINS(get_media_item("pub/a.mkv"), "HTTP/1.1 200");
    ASSERT_STR_CONTAINS(get_media_item(".cache/a.mkv"), "HTTP/1.1 404");
    ASSERT_STR_CONTAINS(get_media_item("$x/a.mkv"), "HTTP/1.1 404");
    ASSERT_STR_CONTAINS(get_media_item("pub/.b.mkv"), "HTTP/1.1 404");
    /* ... also once the path is cleaned up */
    ASSERT_STR_CONTAINS(get_media_item("pub/../.cache/a.mkv"), "HTTP/1.1 404");
    ASSERT_STR_CONTAINS(get_media_item("%2Ecache/a.mkv"), "HTTP/1.1 404");
}

TEST(per_ip_transfer_limit_refuses_with_500_and_recovers)
{
    ensure_media_dir();
    init_threads_once();
    test_mkpath("pub");
    test_mkfile("pub/a.mkv", 10);

    struct in_addr me;
    inet_pton(AF_INET, "127.0.0.1", &me);
    int saved = max_connections_per_ip;
    max_connections_per_ip = 1;

    ASSERT_INT_EQ(acquire_transfer_slot(me), 0);        /* one transfer running */
    ASSERT_STR_CONTAINS(get_media_item("pub/a.mkv"), "HTTP/1.1 500");
    release_transfer_slot(me);
    ASSERT_STR_CONTAINS(get_media_item("pub/a.mkv"), "HTTP/1.1 200");

    max_connections_per_ip = saved;
}
