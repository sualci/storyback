/* Host-side tests for the EPUB analyzer. EPUBs are generated on the fly with
 * miniz, so no binary fixtures are needed and every structure is visible here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../third_party/miniz/miniz.h"
#include "../../src/epub/pbr_cfi.h"
#include "../../src/epub/pbr_epub.h"
#include "../../src/epub/pbr_xml.h"

static int g_checks = 0;
static int g_failures = 0;
static const char *g_tmp = ".";

#define CHECK(cond) \
  do { \
    g_checks++; \
    if (!(cond)) { g_failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_ST(expected, actual) \
  do { \
    PbrStatus e_ = (expected), a_ = (actual); \
    g_checks++; \
    if (e_ != a_) { \
      g_failures++; \
      printf("FAIL %s:%d: expected '%s' got '%s'\n", __FILE__, __LINE__, \
             pbr_status_string(e_), pbr_status_string(a_)); \
    } \
  } while (0)

#define CHECK_STR(expected, actual) \
  do { \
    const char *e_ = (expected), *a_ = (actual); \
    g_checks++; \
    if (!a_ || strcmp(e_, a_) != 0) { \
      g_failures++; \
      printf("FAIL %s:%d:\n  expected: [%s]\n  actual:   [%s]\n", __FILE__, __LINE__, e_, a_ ? a_ : "(null)"); \
    } \
  } while (0)

typedef struct {
  const char *name;
  const char *data;
  size_t len; /* 0 = strlen(data) */
} Entry;

static void make_epub(const char *file, const Entry *entries, size_t n)
{
  mz_zip_archive z;
  size_t i;
  memset(&z, 0, sizeof(z));
  if (!mz_zip_writer_init_file(&z, file, 0)) {
    printf("cannot create %s\n", file);
    exit(2);
  }
  for (i = 0; i < n; i++) {
    size_t len = entries[i].len ? entries[i].len : strlen(entries[i].data);
    if (!mz_zip_writer_add_mem(&z, entries[i].name, entries[i].data, len,
                               (mz_uint)(i == 0 ? MZ_NO_COMPRESSION : MZ_DEFAULT_COMPRESSION))) {
      printf("cannot add %s\n", entries[i].name);
      exit(2);
    }
  }
  mz_zip_writer_finalize_archive(&z);
  mz_zip_writer_end(&z);
}

static const char *MIMETYPE = "application/epub+zip";
static const char *CONTAINER =
  "<?xml version=\"1.0\"?>\n"
  "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
  "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/>"
  "</rootfiles></container>";

static const char *OPF =
  "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
  "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\">\n"
  "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>T</dc:title></metadata>\n"
  "<manifest>\n"
  "<item id=\"ch1\" href=\"text/ch01.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
  "<item id=\"notes\" href=\"text/notes.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
  "<item id=\"ch2\" href=\"../OEBPS/text/ch02.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
  "<item id=\"ch3\" href=\"text/ch%2003.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
  "<item id=\"img\" href=\"img/c.png\" media-type=\"image/png\"/>\n"
  "</manifest>\n"
  "<spine><itemref idref=\"ch1\"/><itemref idref=\"notes\" linear=\"no\"/>"
  "<itemref idref=\"ch2\"/><itemref idref=\"ch3\"/></spine>\n"
  "</package>";

static const char *CH1 =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
  "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n"
  "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Uno</title><style>p{color:red}</style></head>"
  "<body><h1 id=\"t1\">Capitulo uno</h1>"
  "<p id=\"p1\">Alpha &amp; Beta&nbsp;gamma <em id=\"e1\">delta</em> epsilon<!-- c --> zeta &mdash; eta &#x1F600; theta.</p>"
  "<p id=\"p2\">Segundo parrafo SPOILER1.</p></body></html>";

static const char *CH1_FULL =
  "Capitulo uno\n"
  "Alpha & Beta\xC2\xA0gamma delta epsilon zeta \xE2\x80\x94 eta \xF0\x9F\x98\x80 theta.\n"
  "Segundo parrafo SPOILER1.";

static const char *CH2 =
  "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><div>"
  "<p>Chapter two starts &copy; 2024.<br/>Line two &#233;t&#xE9;.</p>"
  "<p><![CDATA[a < b]]> and more SPOILER2.</p></div></body></html>";

static const char *CH3 =
  "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>T</title></head><body><p>Third SPOILER3.</p></body></html>";

static const char *NOTES =
  "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><p>NOTE text.</p></body></html>";

static char *path_for(const char *name)
{
  static char bufs[8][512];
  static int k = 0;
  char *b = bufs[k++ % 8];
  snprintf(b, 512, "%s/%s", g_tmp, name);
  return b;
}

static char *make_sample(const char *name)
{
  Entry e[] = {
    {"mimetype", MIMETYPE, 0},
    {"META-INF/container.xml", CONTAINER, 0},
    {"OEBPS/content.opf", OPF, 0},
    {"OEBPS/text/ch01.xhtml", CH1, 0},
    {"OEBPS/text/notes.xhtml", NOTES, 0},
    {"OEBPS/text/ch02.xhtml", CH2, 0},
    {"OEBPS/text/ch 03.xhtml", CH3, 0},
  };
  char *p = path_for(name);
  make_epub(p, e, sizeof(e) / sizeof(e[0]));
  return p;
}

static PbrStatus extract(PbrEpub *e, const char *cfi, int trim, char **text)
{
  PbrExtractOptions o = pbr_extract_options_default();
  PbrExtractResult r;
  PbrStatus st;
  o.trim_partial_word = trim;
  st = pbr_epub_text_before(e, cfi, &o, &r);
  *text = NULL;
  if (st == PBR_OK) {
    *text = r.text;
    r.text = NULL;
  } else {
    CHECK(r.text == NULL);
  }
  return st;
}

static char *join(const char *a, const char *b)
{
  char *s = (char *)malloc(strlen(a) + strlen(b) + 1);
  strcpy(s, a);
  strcat(s, b);
  return s;
}

#define EXPECT_TEXT(epub, cfi, trim, expected) \
  do { \
    char *t_ = NULL; \
    PbrStatus s_ = extract((epub), (cfi), (trim), &t_); \
    CHECK_ST(PBR_OK, s_); \
    if (s_ == PBR_OK) CHECK_STR((expected), t_); \
    free(t_); \
  } while (0)

#define EXPECT_ERR(epub, cfi, code) \
  do { \
    char *t_ = NULL; \
    PbrStatus s_ = extract((epub), (cfi), 1, &t_); \
    CHECK_ST((code), s_); \
    CHECK(t_ == NULL); \
    free(t_); \
  } while (0)

/* ---------- tests ---------- */

static void test_cfi_parser(void)
{
  PbrCfi c;
  CHECK_ST(PBR_OK, pbr_cfi_parse("pbr:/webkit?##epubcfi(/6/14!/4/2/36/1:0)", &c));
  CHECK(c.npkg == 2 && c.pkg[0].index == 6 && c.pkg[1].index == 14);
  CHECK(c.has_indirection && c.ndoc == 4 && c.doc[3].index == 1);
  CHECK(c.has_offset && c.offset == 0);
  CHECK_ST(PBR_OK, pbr_cfi_parse("epubcfi(/6/14!)", &c));
  CHECK(c.has_indirection && c.ndoc == 0 && !c.has_offset);
  CHECK_ST(PBR_OK, pbr_cfi_parse("epubcfi(/6/4[chap01ref]!/4[body01]/10[para05]/3:10[yyy])", &c));
  CHECK(c.pkg[1].has_assertion && strcmp(c.pkg[1].assertion, "chap01ref") == 0);
  CHECK(c.doc[1].has_assertion && strcmp(c.doc[1].assertion, "para05") == 0);
  CHECK(c.offset == 10);
  CHECK_ST(PBR_OK, pbr_cfi_parse("epubcfi(/6/4[a^]b;s=x]!/4)", &c));
  CHECK(strcmp(c.pkg[1].assertion, "a]b") == 0);

  CHECK_ST(PBR_ERR_ARG, pbr_cfi_parse(NULL, &c));
  CHECK_ST(PBR_ERR_CFI_FORMAT, pbr_cfi_parse("", &c));
  CHECK_ST(PBR_ERR_CFI_FORMAT, pbr_cfi_parse("pbr:/word?page=1&offs=398", &c));
  CHECK_ST(PBR_ERR_CFI_FORMAT, pbr_cfi_parse("pbr:/webkit?##/6/2", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi()", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/2!/4", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/2!/4/1:)", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/0!/4)", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/02!/4)", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/99999999999!/4)", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/2!/4/2:3)", &c)); /* offset after element step */
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/2:3)", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/2[abc!/4)", &c));
  CHECK_ST(PBR_ERR_CFI_SYNTAX, pbr_cfi_parse("epubcfi(/6/2!/4)junk", &c));
  CHECK_ST(PBR_ERR_CFI_UNSUPPORTED, pbr_cfi_parse("epubcfi(/6/2!/4/1:3,/1:5)", &c));
  CHECK_ST(PBR_ERR_CFI_UNSUPPORTED, pbr_cfi_parse("epubcfi(/6/2!/4/1:3~1.5)", &c));
  CHECK_ST(PBR_ERR_CFI_UNSUPPORTED, pbr_cfi_parse("epubcfi(/6/2!/4/1:3@10:20)", &c));
  CHECK_ST(PBR_ERR_CFI_UNSUPPORTED, pbr_cfi_parse("epubcfi(/6/2!/4!/2)", &c));
}

/* Sign of pbr_cfi_compare(a, b), or 99 when one does not parse. */
static int cfi_order(const char *a, const char *b)
{
  PbrCfi x, y;
  int c;
  if (pbr_cfi_parse(a, &x) != PBR_OK || pbr_cfi_parse(b, &y) != PBR_OK) return 99;
  c = pbr_cfi_compare(&x, &y);
  return c < 0 ? -1 : c > 0;
}

static void test_cfi_compare(void)
{
  CHECK(cfi_order("epubcfi(/6/4!/4/4/1:28)", "epubcfi(/6/4!/4/4/1:28)") == 0);
  CHECK(cfi_order("pbr:/webkit?##epubcfi(/6/4!/4/4/1:28)", "epubcfi(/6/4[x]!/4/4[p2]/1:28)") == 0);
  CHECK(cfi_order("epubcfi(/6/4!/4/4/1:5)", "epubcfi(/6/4!/4/4/1:28)") == -1); /* offset */
  CHECK(cfi_order("epubcfi(/6/4!/4/4/1:28)", "epubcfi(/6/4!/4/4/1:5)") == 1);
  CHECK(cfi_order("epubcfi(/6/4!/4/4/1:99)", "epubcfi(/6/4!/4/6/1:0)") == -1); /* next paragraph */
  CHECK(cfi_order("epubcfi(/6/10!/4/2/1:0)", "epubcfi(/6/4!/4/90/1:500)") == 1); /* later chapter */
  CHECK(cfi_order("epubcfi(/6/4!/4/4)", "epubcfi(/6/4!/4/4/1:0)") == -1); /* element before its text */
  CHECK(cfi_order("epubcfi(/6/4!)", "epubcfi(/6/4!/4/2/1:0)") == -1);
  CHECK(cfi_order("epubcfi(/6/4!/4/4/1)", "epubcfi(/6/4!/4/4/1:0)") == 0); /* no offset = 0 */
}

static void test_xml_and_entities(void)
{
  PbrXmlDoc *d = NULL;
  const char *x = "\xEF\xBB\xBF<?xml version=\"1.0\"?><a x='1 &amp; 2'>t&lt;&#65;&#x42;&eacute;&nbsp;&bogus;<b/>\r\nz</a>";
  CHECK_ST(PBR_OK, pbr_xml_parse(x, strlen(x), &d));
  if (d) {
    const PbrXmlNode *a = d->root;
    CHECK(a->nchildren == 3);
    CHECK_STR("t<AB\xC3\xA9\xC2\xA0\xEF\xBF\xBD", a->children[0]->text);
    CHECK(a->children[0]->has_unknown_entity);
    CHECK_STR("\nz", a->children[2]->text);
    CHECK_STR("1 & 2", pbr_xml_attr(a, "x"));
    pbr_xml_free(d);
  }
  CHECK_ST(PBR_ERR_XML, pbr_xml_parse("<a><b></a>", 10, &d));
  CHECK_ST(PBR_ERR_XML, pbr_xml_parse("<a>", 3, &d));
  CHECK_ST(PBR_ERR_XML, pbr_xml_parse("<a/><b/>", 8, &d));
  CHECK_ST(PBR_ERR_XML, pbr_xml_parse("<a>x & y</a>", 12, &d));
  CHECK_ST(PBR_ERR_XML, pbr_xml_parse("<a b=c/>", 8, &d));
  CHECK_ST(PBR_ERR_XML, pbr_xml_parse("text<a/>", 8, &d));
  CHECK_ST(PBR_ERR_ENCODING, pbr_xml_parse("<a>\xFF</a>", 8, &d));
  CHECK_ST(PBR_ERR_ENCODING, pbr_xml_parse("<a>\xC0\x80</a>", 9, &d));
  CHECK_ST(PBR_ERR_ENCODING, pbr_xml_parse("<a>\xED\xA0\x80</a>", 10, &d));
  /* Other encodings EPUBs use: UTF-16 (BOM) and declared Latin-1/Windows-1252
   * become UTF-8; any other mismatch is still refused. */
  {
    static const struct { const char *data; size_t len; PbrStatus st; const char *text; } enc[] = {
      /* UTF-16LE: n-tilde + emoji (surrogate pair) */
      {"\xFF\xFE<\0a\0>\0\xF1\0\x3D\xD8\x00\xDE<\0/\0a\0>\0", 22, PBR_OK, "\xC3\xB1\xF0\x9F\x98\x80"},
      /* UTF-16BE: Cyrillic Pe + CJK "book" (U+66F8) */
      {"\xFE\xFF\0<\0a\0>\x04\x1F\x66\xF8\0<\0/\0a\0>", 20, PBR_OK, "\xD0\x9F\xE6\x9B\xB8"},
      {"\xFF\xFE<\0a\0>\0\x00\xD8<\0/\0a\0>\0", 18, PBR_ERR_ENCODING, NULL}, /* lone surrogate */
      {"\xFF\xFE<\0a\0/\0>", 9, PBR_ERR_ENCODING, NULL},                   /* odd length */
      {"<?xml version='1.0' encoding='ISO-8859-1'?><a>Espa\xF1" "a \x93" "dijo\x94 \xE9</a>", 0, PBR_OK,
       "Espa\xC3\xB1" "a \xE2\x80\x9C" "dijo\xE2\x80\x9D \xC3\xA9"},
      /* (len 0: plain C string) declared Latin-1 but really UTF-8: kept as UTF-8 */
      {"<?xml version=\"1.0\" encoding=\"windows-1252\"?><a>\xC3\xB1</a>", 0, PBR_OK, "\xC3\xB1"},
      {"<?xml version=\"1.0\" encoding=\"Shift_JIS\"?><a>\x82\xA0</a>", 0, PBR_ERR_ENCODING, NULL},
    };
    size_t i;
    for (i = 0; i < sizeof enc / sizeof enc[0]; i++) {
      d = NULL;
      CHECK_ST(enc[i].st, pbr_xml_parse(enc[i].data, enc[i].len ? enc[i].len : strlen(enc[i].data), &d));
      if (d && enc[i].text) {
        CHECK(d->root->nchildren == 1 && d->root->children[0]->is_text);
        if (d->root->nchildren == 1) CHECK_STR(enc[i].text, d->root->children[0]->text);
      }
      pbr_xml_free(d);
    }
  }
  {
    char deep[(PBR_XML_MAX_DEPTH + 10) * 3 + 1];
    size_t i, n = 0;
    for (i = 0; i < PBR_XML_MAX_DEPTH + 5; i++) { deep[n++] = '<'; deep[n++] = 'a'; deep[n++] = '>'; }
    CHECK_ST(PBR_ERR_LIMIT, pbr_xml_parse(deep, n, &d));
  }
}

static void test_open_and_spine(void)
{
  PbrEpub *e = NULL;
  char *p = make_sample("pbr_sample.epub");
  make_sample("pbr_probe_sample.epub"); /* kept for the epub_probe smoke test */
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;
  CHECK_STR("OEBPS/content.opf", pbr_epub_opf_path(e));
  CHECK(pbr_epub_spine_count(e) == 4);
  CHECK_STR("OEBPS/text/ch01.xhtml", pbr_epub_spine_href(e, 0));
  CHECK_STR("OEBPS/text/notes.xhtml", pbr_epub_spine_href(e, 1));
  CHECK_STR("OEBPS/text/ch02.xhtml", pbr_epub_spine_href(e, 2)); /* ../ normalized */
  CHECK_STR("OEBPS/text/ch 03.xhtml", pbr_epub_spine_href(e, 3)); /* %20 decoded */
  CHECK(pbr_epub_spine_linear(e, 0) == 1 && pbr_epub_spine_linear(e, 1) == 0);
  CHECK(pbr_epub_spine_href(e, 4) == NULL);
  pbr_epub_close(e);
  remove(p);
}

static void test_resolve(void)
{
  PbrEpub *e = NULL;
  PbrResolved r;
  char *p = make_sample("pbr_resolve.epub");
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;

  CHECK_ST(PBR_OK, pbr_epub_resolve(e, "pbr:/webkit?##epubcfi(/6/2!/4/4/1:5)", &r));
  CHECK(r.spine_index == 0 && r.precision == PBR_PRECISION_TEXT);
  CHECK_STR("OEBPS/text/ch01.xhtml", r.href);
  CHECK_STR("ch1", r.idref);
  CHECK_STR("p1", r.element_id);
  CHECK(r.text_offset == 5 && r.chunk_length == 19);

  CHECK_ST(PBR_OK, pbr_epub_resolve(e, "epubcfi(/6/6!/2/2/4)", &r));
  CHECK(r.spine_index == 2 && r.precision == PBR_PRECISION_ELEMENT);
  CHECK_ST(PBR_OK, pbr_epub_resolve(e, "epubcfi(/6/8!)", &r));
  CHECK(r.spine_index == 3 && r.precision == PBR_PRECISION_CHAPTER_START);
  CHECK_STR("OEBPS/text/ch 03.xhtml", r.href);

  CHECK_ST(PBR_ERR_CFI_SPINE, pbr_epub_resolve(e, "epubcfi(/4/2!/4)", &r));
  CHECK(r.href[0] == '\0');
  pbr_epub_close(e);
  remove(p);
}

static void test_extract_basic(void)
{
  PbrEpub *e = NULL;
  char *p = make_sample("pbr_extract.epub");
  char *s;
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;

  EXPECT_TEXT(e, "pbr:/webkit?##epubcfi(/6/2!)", 1, "");
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/1:0)", 1, "Capitulo uno");
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/1:5)", 1, "Capitulo uno\nAlpha");
  /* mid-word cut: partial word dropped by default, kept when trim is off */
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/1:3)", 1, "Capitulo uno");
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/1:3)", 0, "Capitulo uno\nAlp");
  /* inside <em>, with id assertions */
  EXPECT_TEXT(e, "epubcfi(/6/2[ch1]!/4/4[p1]/2[e1]/1:2)", 1, "Capitulo uno\nAlpha & Beta\xC2\xA0gamma");
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/2/1:5)", 1, "Capitulo uno\nAlpha & Beta\xC2\xA0gamma delta");
  /* text chunk after <em> spans two text nodes separated by a comment */
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/3:8)", 1, "Capitulo uno\nAlpha & Beta\xC2\xA0gamma delta epsilon");
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/3:20)", 1,
              "Capitulo uno\nAlpha & Beta\xC2\xA0gamma delta epsilon zeta \xE2\x80\x94 eta");
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/4/3:22)", 1,
              "Capitulo uno\nAlpha & Beta\xC2\xA0gamma delta epsilon zeta \xE2\x80\x94 eta \xF0\x9F\x98\x80");
  EXPECT_ERR(e, "epubcfi(/6/2!/4/4/3:21)", PBR_ERR_CFI_OFFSET); /* inside surrogate pair */
  /* element target: stops before the element */
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/6)", 1,
              "Capitulo uno\nAlpha & Beta\xC2\xA0gamma delta epsilon zeta \xE2\x80\x94 eta \xF0\x9F\x98\x80 theta.");
  /* chunk end reached exactly */
  EXPECT_TEXT(e, "epubcfi(/6/2!/4/6/1:25)", 0, CH1_FULL);

  /* later chapters: whole earlier text, non-linear notes skipped */
  EXPECT_TEXT(e, "epubcfi(/6/4!)", 1, CH1_FULL);
  EXPECT_TEXT(e, "epubcfi(/6/6!)", 1, CH1_FULL);
  EXPECT_TEXT(e, "epubcfi(/6/6!/2/2/2/3:8)", 1,
              (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two")));
  free(s);
  EXPECT_TEXT(e, "epubcfi(/6/6!/2/2/2/3:9)", 1, (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two")));
  free(s);
  EXPECT_TEXT(e, "epubcfi(/6/6!/2/2/2/3:10)", 1, (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two")));
  free(s);
  EXPECT_TEXT(e, "epubcfi(/6/6!/2/2/2/3:10)", 0,
              (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two \xC3\xA9")));
  free(s);
  EXPECT_TEXT(e, "epubcfi(/6/6!/2/2/4)", 1,
              (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two \xC3\xA9t\xC3\xA9.")));
  free(s);
  EXPECT_TEXT(e, "epubcfi(/6/6!/2/2/4/1:5)", 1,
              (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two \xC3\xA9t\xC3\xA9.\na < b")));
  free(s);
  EXPECT_TEXT(e, "epubcfi(/6/8!)", 1,
              (s = join(CH1_FULL, "\nChapter two starts \xC2\xA9 2024.\nLine two \xC3\xA9t\xC3\xA9.\na < b and more SPOILER2.")));
  free(s);
  /* a position in the non-linear document itself is allowed */
  EXPECT_TEXT(e, "epubcfi(/6/4!/2/2/1:4)", 1, (s = join(CH1_FULL, "\nNOTE")));
  free(s);
  pbr_epub_close(e);
  remove(p);
}

static int is_prefix_after_trim(const char *cut, const char *full)
{
  size_t n = strlen(cut);
  while (n > 0 && (cut[n - 1] == ' ' || cut[n - 1] == '\n')) n--;
  return strncmp(cut, full, n) == 0;
}

/* Anti-spoiler property: for every offset the output is a prefix of the text
 * at the end of the chunk and never contains content located later. */
static void test_never_includes_later_text(void)
{
  PbrEpub *e = NULL;
  char *p = make_sample("pbr_prop.epub");
  struct { const char *fmt; unsigned long len; const char *later; } cases[] = {
    {"epubcfi(/6/2!/4/4/1:%lu)", 19, "delta"},
    {"epubcfi(/6/2!/4/4/3:%lu)", 29, "theta"},
    {"epubcfi(/6/2!/4/6/1:%lu)", 25, "SPOILER1"},
    {"epubcfi(/6/6!/2/2/2/3:%lu)", 13, "\xC3\xA9t\xC3\xA9"},
    {"epubcfi(/6/6!/2/2/4/1:%lu)", 5 + 19, "SPOILER2"},
  };
  size_t k;
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;
  for (k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
    char pos[128], *full = NULL;
    unsigned long o;
    size_t prev_len = 0;
    snprintf(pos, sizeof(pos), cases[k].fmt, cases[k].len);
    {
      PbrStatus st = extract(e, pos, 0, &full);
      if (st != PBR_OK) {
        /* chunk length guess in this table must be exact; failing here is a test bug */
        CHECK_ST(PBR_OK, st);
        continue;
      }
    }
    for (o = 0; o <= cases[k].len; o++) {
      char *t = NULL;
      PbrStatus st;
      snprintf(pos, sizeof(pos), cases[k].fmt, o);
      st = extract(e, pos, 0, &t);
      if (st == PBR_ERR_CFI_OFFSET) { free(t); continue; } /* surrogate interior */
      CHECK_ST(PBR_OK, st);
      if (st == PBR_OK) {
        CHECK(is_prefix_after_trim(t, full));
        CHECK(strlen(t) >= prev_len);
        prev_len = strlen(t);
        if (o == 0 && k == 0) CHECK(strstr(t, "delta") == NULL);
      }
      free(t);
    }
    /* one past the end must fail, never extend into later content */
    snprintf(pos, sizeof(pos), cases[k].fmt, cases[k].len + 1);
    EXPECT_ERR(e, pos, PBR_ERR_CFI_OFFSET);
    (void)cases[k].later;
    free(full);
  }
  /* Concrete spoiler checks across chapters */
  {
    char *t = NULL;
    CHECK_ST(PBR_OK, extract(e, "epubcfi(/6/2!/4/4/1:5)", 1, &t));
    CHECK(t && !strstr(t, "SPOILER") && !strstr(t, "Chapter two") && !strstr(t, "delta"));
    free(t);
    CHECK_ST(PBR_OK, extract(e, "epubcfi(/6/8!)", 1, &t));
    CHECK(t && !strstr(t, "Third") && !strstr(t, "SPOILER3") && !strstr(t, "NOTE"));
    free(t);
  }
  pbr_epub_close(e);
  remove(p);
}

static void test_cfi_errors_against_epub(void)
{
  PbrEpub *e = NULL;
  char *p = make_sample("pbr_errors.epub");
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;
  EXPECT_ERR(e, "pbr:/word?page=1&offs=398", PBR_ERR_CFI_FORMAT);
  EXPECT_ERR(e, "epubcfi(/6/2)", PBR_ERR_CFI_NO_DOCUMENT);
  EXPECT_ERR(e, "epubcfi(/4/2!/4)", PBR_ERR_CFI_SPINE);
  EXPECT_ERR(e, "epubcfi(/6/3!/4)", PBR_ERR_CFI_SPINE);
  EXPECT_ERR(e, "epubcfi(/6/2/4!/4)", PBR_ERR_CFI_SPINE);
  EXPECT_ERR(e, "epubcfi(/6/10!/4)", PBR_ERR_CFI_SPINE);
  EXPECT_ERR(e, "epubcfi(/6!/4)", PBR_ERR_CFI_SPINE);
  EXPECT_ERR(e, "epubcfi(/6/2[nope]!/4)", PBR_ERR_CFI_ASSERTION);
  EXPECT_ERR(e, "epubcfi(/6/2!/4/4[p2]/1:1)", PBR_ERR_CFI_ASSERTION);
  EXPECT_ERR(e, "epubcfi(/6/2!/4/4/1:99)", PBR_ERR_CFI_OFFSET);
  EXPECT_ERR(e, "epubcfi(/6/2!/2/2/1:1)", PBR_ERR_NOT_CONTENT); /* <head><title> */
  EXPECT_ERR(e, "epubcfi(/6/2!/2/4/1:1)", PBR_ERR_NOT_CONTENT); /* <style> */
  EXPECT_ERR(e, "epubcfi(/6/2!/4/10)", PBR_ERR_CFI_NOT_FOUND);
  EXPECT_ERR(e, "epubcfi(/6/2!/4/4/9:0)", PBR_ERR_CFI_NOT_FOUND);
  EXPECT_ERR(e, "epubcfi(/6/2!/4/4/1/2)", PBR_ERR_CFI_NOT_FOUND);
  EXPECT_ERR(e, "epubcfi(/6/6!/4)", PBR_ERR_CFI_NOT_FOUND); /* ch2 has no <head>: body is /2 */
  /* text assertion after the offset is a hint only */
  {
    char *t = NULL;
    CHECK_ST(PBR_OK, extract(e, "epubcfi(/6/2!/4/4/1:2[abc,def])", 1, &t));
    free(t);
  }
  pbr_epub_close(e);
  remove(p);
}

static void test_container_and_drm(void)
{
  PbrEpub *e = NULL;
  Entry base[] = {
    {"mimetype", MIMETYPE, 0},
    {"META-INF/container.xml", CONTAINER, 0},
    {"OEBPS/content.opf", OPF, 0},
    {"OEBPS/text/ch01.xhtml", CH1, 0},
    {"META-INF/encryption.xml", NULL, 0},
  };
  const char *aes =
    "<encryption xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
    "<EncryptedData xmlns=\"http://www.w3.org/2001/04/xmlenc#\"><EncryptionMethod Algorithm=\"http://www.w3.org/2001/04/xmlenc#aes128-cbc\"/>"
    "<CipherData><CipherReference URI=\"OEBPS/text/ch01.xhtml\"/></CipherData></EncryptedData></encryption>";
  const char *fonts =
    "<encryption xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
    "<EncryptedData xmlns=\"http://www.w3.org/2001/04/xmlenc#\"><EncryptionMethod Algorithm=\"http://www.idpf.org/2008/embedding\"/>"
    "<CipherData><CipherReference URI=\"OEBPS/f.otf\"/></CipherData></EncryptedData></encryption>";
  char *p = path_for("pbr_drm.epub");

  base[4].data = aes;
  make_epub(p, base, 5);
  CHECK_ST(PBR_ERR_DRM, pbr_epub_open(p, &e));
  CHECK(e == NULL);

  base[4].data = fonts;
  make_epub(p, base, 5);
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  pbr_epub_close(e);
  e = NULL;

  base[4].name = "META-INF/rights.xml";
  base[4].data = "<rights/>";
  make_epub(p, base, 5);
  CHECK_ST(PBR_ERR_DRM, pbr_epub_open(p, &e));

  base[4].name = "META-INF/encryption.xml";
  base[4].data = "<encryption><broken>";
  make_epub(p, base, 5);
  CHECK_ST(PBR_ERR_DRM, pbr_epub_open(p, &e)); /* cannot prove it is only fonts */

  {
    Entry noc[] = {{"mimetype", MIMETYPE, 0}, {"OEBPS/content.opf", OPF, 0}};
    make_epub(p, noc, 2);
    CHECK_ST(PBR_ERR_CONTAINER, pbr_epub_open(p, &e));
  }
  {
    Entry noopf[] = {{"mimetype", MIMETYPE, 0}, {"META-INF/container.xml", CONTAINER, 0}};
    make_epub(p, noopf, 2);
    CHECK_ST(PBR_ERR_OPF, pbr_epub_open(p, &e));
  }
  {
    FILE *f = fopen(p, "wb");
    if (f) { fputs("this is not a zip file at all", f); fclose(f); }
    CHECK_ST(PBR_ERR_ZIP, pbr_epub_open(p, &e));
  }
  CHECK_ST(PBR_ERR_ZIP, pbr_epub_open(path_for("pbr_does_not_exist.epub"), &e));
  CHECK_ST(PBR_ERR_ARG, pbr_epub_open(NULL, &e));
  remove(p);
}

static void test_document_problems(void)
{
  PbrEpub *e = NULL;
  char *p = path_for("pbr_bad.epub");
  const char *opf2 =
    "<package xmlns=\"http://www.idpf.org/2007/opf\"><metadata/>"
    "<manifest>"
    "<item id=\"a\" href=\"a.xhtml\" media-type=\"application/xhtml+xml\"/>"
    "<item id=\"b\" href=\"b.xhtml\" media-type=\"application/xhtml+xml\"/>"
    "<item id=\"c\" href=\"missing.xhtml\" media-type=\"application/xhtml+xml\"/>"
    "<item id=\"d\" href=\"../../evil.xhtml\" media-type=\"application/xhtml+xml\"/>"
    "<item id=\"f\" href=\"f.xhtml\" media-type=\"application/xhtml+xml\"/>"
    "<item id=\"g\" href=\"g.xhtml\" media-type=\"application/xhtml+xml\"/>"
    "</manifest>"
    "<spine><itemref idref=\"a\"/><itemref idref=\"b\"/><itemref idref=\"c\"/><itemref idref=\"d\"/>"
    "<itemref idref=\"f\"/><itemref idref=\"g\"/></spine></package>";
  Entry en[] = {
    {"mimetype", MIMETYPE, 0},
    {"META-INF/container.xml", "<container><rootfiles><rootfile full-path=\"content.opf\"/></rootfiles></container>", 0},
    {"content.opf", opf2, 0},
    {"a.xhtml", "<html><body><p>Good A</p><p>unclosed</body></html>", 0},
    {"b.xhtml", "<html><body><p id=\"x\">Known &amp; unknown &foo; entity</p></body></html>", 0},
    {"f.xhtml", "<html><body><p>bad ", 0},
    {"g.xhtml", "<html><body><p>caf\xFF" "x</p></body></html>", 0},
  };
  char *t = NULL;
  en[5].len = strlen("<html><body><p>bad ");
  make_epub(p, en, sizeof(en) / sizeof(en[0]));
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;

  /* malformed target document */
  EXPECT_ERR(e, "epubcfi(/6/2!/2/2/1:2)", PBR_ERR_XML);
  /* unknown entity in the target chunk: length of the replacement is unknown */
  EXPECT_ERR(e, "epubcfi(/6/4!/2/2/1:3)", PBR_ERR_CFI_AMBIGUOUS);
  EXPECT_ERR(e, "epubcfi(/6/4!/2/2/1:0)", PBR_ERR_CFI_AMBIGUOUS);
  /* missing / unsafe / bad-encoding targets */
  EXPECT_ERR(e, "epubcfi(/6/6!)", PBR_ERR_ZIP_ENTRY);
  EXPECT_ERR(e, "epubcfi(/6/8!)", PBR_ERR_ZIP_ENTRY);
  EXPECT_ERR(e, "epubcfi(/6/12!/2/2/1:1)", PBR_ERR_ENCODING);
  /* a broken earlier chapter makes the whole extraction fail: no partial text */
  CHECK_ST(PBR_ERR_XML, extract(e, "epubcfi(/6/10!)", 1, &t));
  CHECK(t == NULL);
  pbr_epub_close(e);
  remove(p);
}

static void test_guide_before_spine(void)
{
  PbrEpub *e = NULL;
  char *p = path_for("pbr_guide.epub");
  const char *opf =
    "<package xmlns=\"http://www.idpf.org/2007/opf\"><metadata/><guide/>"
    "<manifest><item id=\"a\" href=\"a.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
    "<spine><itemref idref=\"a\"/></spine></package>";
  Entry en[] = {
    {"mimetype", MIMETYPE, 0},
    {"META-INF/container.xml", CONTAINER, 0},
    {"OEBPS/content.opf", opf, 0},
    {"OEBPS/a.xhtml", "<html><body><p>Hello world</p></body></html>", 0},
  };
  make_epub(p, en, 4);
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;
  EXPECT_ERR(e, "epubcfi(/6/2!/2/2/1:5)", PBR_ERR_CFI_SPINE); /* /6 is <manifest> here */
  EXPECT_TEXT(e, "epubcfi(/8/2!/2/2/1:5)", 1, "Hello");
  pbr_epub_close(e);
  remove(p);
}

static void test_output_limit(void)
{
  PbrEpub *e = NULL;
  char *p = make_sample("pbr_limit.epub");
  PbrExtractOptions o = pbr_extract_options_default();
  PbrExtractResult r;
  CHECK_ST(PBR_OK, pbr_epub_open(p, &e));
  if (!e) return;
  o.max_output_bytes = 20;
  CHECK_ST(PBR_ERR_LIMIT, pbr_epub_text_before(e, "epubcfi(/6/8!)", &o, &r));
  CHECK(r.text == NULL);
  CHECK_ST(PBR_ERR_ARG, pbr_epub_text_before(e, NULL, &o, &r));
  pbr_epub_close(e);
  remove(p);
}

int main(int argc, char **argv)
{
  if (argc > 1) g_tmp = argv[1];
  test_cfi_parser();
  test_cfi_compare();
  test_xml_and_entities();
  test_open_and_spine();
  test_resolve();
  test_extract_basic();
  test_never_includes_later_text();
  test_cfi_errors_against_epub();
  test_container_and_drm();
  test_document_problems();
  test_guide_before_spine();
  test_output_limit();
  printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
