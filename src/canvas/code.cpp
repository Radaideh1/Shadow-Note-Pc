#include "code.h"
#include "richtext.h"
#include "ui/theme.h"
#include <QAbstractTextDocumentLayout>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextDocument>
#include <QTextTable>

namespace sn::code {

using Re = QRegularExpression;

namespace {
struct Language {
    const char *id, *label, *names; // names: what else it is called
    const char *keywords, *control, *types;
    const char *line;               // what starts a comment to the end of the line, parted by spaces
    const char *open, *close;       // a comment over several lines
    const char *quotes;
    bool anyCase;
};
}

#define C_CONTROL "if else for while do switch case default break continue return goto"
static const Language kLanguages[]{
    {"text", "Plain text", "plaintext plain txt none", "", "", "", "", "", "", "", false},
    {"python", "Python", "py python3 pyspark ipython jupyter", "and as class def global in is lambda None nonlocal not or True False self cls async",
     "assert await break continue del elif else except finally for from if import pass raise return try while with yield match case",
     "int float str bool list dict set tuple object bytes type range Exception ValueError TypeError KeyError IndexError", "#", "", "", "\"'", false},
    {"javascript", "JavaScript", "js jsx node mjs", "var let const function class extends new this super typeof instanceof in of void delete null undefined true false async static get set",
     C_CONTROL " try catch finally throw import export from as await yield", "Array Object String Number Boolean Promise Map Set Date Math JSON RegExp Error", "//", "/*", "*/", "\"'`", false},
    {"typescript", "TypeScript", "ts tsx", "var let const function class extends implements interface type enum namespace new this super typeof instanceof in of void delete null undefined true false async static get set public private protected readonly abstract declare keyof",
     C_CONTROL " try catch finally throw import export from as await yield", "string number boolean any unknown never Array Object String Number Boolean Promise Map Set Date Math JSON RegExp Error Record Partial", "//", "/*", "*/", "\"'`", false},
    {"java", "Java", "", "abstract class enum extends final implements import instanceof interface native new null package private protected public static super synchronized this throws transient true false volatile void boolean byte char double float int long short var record",
     C_CONTROL " try catch finally throw assert yield", "String Integer Double Boolean Object List ArrayList Map HashMap Set HashSet Scanner System Math Exception Override", "//", "/*", "*/", "\"'", false},
    {"c", "C", "h", "auto char const double enum extern float int long register short signed sizeof static struct typedef union unsigned void volatile inline restrict NULL",
     C_CONTROL, "size_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t FILE bool", "//", "/*", "*/", "\"'", false},
    {"cpp", "C++", "c++ cc cxx hpp arduino ino", "alignas alignof auto bool char class concept const constexpr consteval const_cast decltype delete double dynamic_cast enum explicit extern false final float friend inline int long mutable namespace new noexcept nullptr operator override private protected public register reinterpret_cast requires short signed sizeof static static_cast struct template this thread_local true typedef typeid typename union unsigned using virtual void volatile wchar_t NULL",
     C_CONTROL " try catch throw co_await co_return co_yield", "std string vector map set pair unique_ptr shared_ptr size_t uint8_t uint16_t uint32_t uint64_t int8_t int16_t int32_t int64_t", "//", "/*", "*/", "\"'", false},
    {"csharp", "C#", "c# cs dotnet", "abstract as base bool byte char class const decimal delegate double enum event explicit extern false fixed float get implicit in init int interface internal is lock long namespace new null object operator out override params private protected public readonly record ref sbyte sealed set short sizeof static string struct this true typeof uint ulong unchecked unsafe ushort using var virtual void volatile async dynamic",
     C_CONTROL " try catch finally throw foreach await yield when", "String Console List Dictionary Task Exception Math DateTime Guid IEnumerable", "//", "/*", "*/", "\"'", false},
    {"go", "Go", "golang", "chan const func interface map package struct type var nil true false iota", C_CONTROL " defer fallthrough go range select import",
     "string int int8 int16 int32 int64 uint uint8 uint16 uint32 uint64 byte rune float32 float64 bool error any", "//", "/*", "*/", "\"'`", false},
    {"rust", "Rust", "rs", "as async const crate dyn enum extern false fn impl let mod move mut pub ref self Self static struct super trait true type union unsafe use where",
     "if else for while loop match break continue return await in", "i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Some None Result Ok Err Box", "//", "/*", "*/", "\"", false},
    {"kotlin", "Kotlin", "kt", "abstract as class companion const data enum false final fun in init inline interface internal is lateinit null object open override package private protected public sealed super suspend this true val var vararg",
     "if else for while do when break continue return try catch finally throw import", "String Int Long Double Float Boolean Char Unit Any List Map Set", "//", "/*", "*/", "\"'", false},
    {"swift", "Swift", "", "actor as associatedtype class deinit enum extension false fileprivate final func in init inout internal is lazy let mutating nil open override private protocol public self Self some static struct subscript super true typealias var weak where async",
     "if else for while repeat switch case default break continue return guard defer do try catch throw throws import await fallthrough", "String Int Double Float Bool Character Array Dictionary Set Any View", "//", "/*", "*/", "\"", false},
    {"php", "PHP", "", "abstract array as class clone const echo extends false final fn function global implements instanceof interface namespace new null print private protected public static trait true use var and or xor",
     C_CONTROL " elseif foreach endforeach endif endwhile try catch finally throw require include require_once include_once", "string int float bool mixed self", "// #", "/*", "*/", "\"'", true},
    {"ruby", "Ruby", "rb", "alias and class def defined? false in module nil not or self super true undef", "begin break case do else elsif end ensure for if next redo rescue retry return then unless until when while yield require",
     "String Integer Array Hash Float Symbol", "#", "", "", "\"'", false},
    {"sql", "SQL", "mysql postgresql postgres sqlite tsql plsql sparksql", "select from where insert into values update set delete create table alter drop view index database schema primary key foreign references unique not null default check constraint join inner left right full outer cross on as and or in is like between exists distinct all any union intersect except group by order having limit offset asc desc with recursive over partition rows top auto_increment if add column to grant revoke",
     "case when then else end begin commit rollback declare return", "int integer bigint smallint decimal numeric float real double varchar char text nvarchar date datetime timestamp time boolean bool blob count sum avg min max", "--", "/*", "*/", "'\"", true},
    {"html", "HTML", "xml svg xhtml vue", "", "", "", "", "<!--", "-->", "\"'", true},
    {"css", "CSS", "scss sass less", "important", "", "", "", "/*", "*/", "\"'", true},
    {"json", "JSON", "json5 jsonc", "true false null", "", "", "//", "/*", "*/", "\"", false},
    {"yaml", "YAML", "yml", "true false null yes no", "", "", "#", "", "", "\"'", false},
    {"bash", "Bash", "sh shell zsh console terminal", "echo cd export local readonly source alias sudo set unset declare true false", "if then else elif fi for while until do done case esac in function return break continue exit", "", "#", "", "", "\"'`", false},
    {"powershell", "PowerShell", "ps1 pwsh ps", "function param begin process end filter class enum using", "if else elseif for foreach while do until switch break continue return try catch finally throw exit in", "string int bool array hashtable", "#", "<#", "#>", "\"'", true},
    {"matlab", "MATLAB", "octave", "function global persistent classdef properties methods true false", "if elseif else for while switch case otherwise break continue return try catch end parfor",
     "zeros ones eye linspace size length numel plot figure hold xlabel ylabel title legend disp fprintf sin cos tan exp log sqrt abs sum max min pi inf", "%", "%{", "%}", "\"'", false},
    {"r", "R", "rlang", "function TRUE FALSE NULL NA NaN Inf library require", "if else for while repeat break next return in", "c list data.frame matrix vector factor", "#", "", "", "\"'", false},
    {"verilog", "Verilog", "v sv systemverilog", "module endmodule input output inout wire reg logic parameter localparam assign always always_ff always_comb initial posedge negedge integer genvar generate endgenerate function endfunction task endtask signed",
     "if else case casex casez endcase default for while repeat forever begin end", "", "//", "/*", "*/", "\"", false},
    {"vhdl", "VHDL", "vhd", "library use entity is port architecture of signal variable constant process in out inout buffer component map generic downto to type subtype array and or not xor nand nor all",
     "begin end if then elsif else case when others for loop while generate wait return with select", "std_logic std_logic_vector integer boolean bit bit_vector unsigned signed ieee rising_edge falling_edge", "--", "", "", "\"", true},
    {"asm", "Assembly", "assembly nasm masm mips armasm x86", "mov add sub mul imul div idiv inc dec push pop lea and or xor not shl shr cmp test int nop lw sw li la addi addu subu lb sb move syscall global section db dw dd equ",
     "jmp je jne jz jnz jg jl jge jle call ret beq bne blt bgt j jal jr loop", "eax ebx ecx edx esi edi esp ebp rax rbx rcx rdx rsi rdi rsp rbp al ah bl bh cl ch dl dh ax bx cx dx", "; #", "", "", "\"'", true},
};
#undef C_CONTROL

static const Language *find(const QString &id) {
    for (const Language &l : kLanguages) if (id == QLatin1String(l.id)) return &l;
    return nullptr;
}

QString known(const QString &name) {
    const QString n = name.trimmed().toLower();
    if (n.isEmpty()) return {};
    for (const Language &l : kLanguages)
        if (n == QLatin1String(l.id) || n == QString(l.label).toLower() || QString(l.names).split(' ').contains(n)) return l.id;
    return {};
}

QString label(const QString &language) {
    const Language *l = find(language);
    return l ? l->label : "Code";
}

QStringList languages() {
    QStringList out;
    for (const Language &l : kLanguages) out << l.id;
    return out;
}

QString detect(const QString &text) {
    struct Sign { const char *id; int weight; Re re; };
    const auto many = Re::MultilineOption;
    const auto any = Re::MultilineOption | Re::CaseInsensitiveOption;
    static const QList<Sign> signs{
        {"html", 6, Re(R"(^\s*<(!doctype html|html|head|body|div|span|p|a|ul|table|svg|\?xml)\b[^\n]*>)", any)}, {"html", 3, Re(R"(</[a-z][\w-]*>)", any)},
        {"php", 9, Re(R"(<\?php)", any)}, {"php", 3, Re(R"(^\s*\$\w+\s*=[^\n]*;\s*$)", many)},
        {"python", 5, Re(R"(^\s*def \w+\(.*\).*:)", many)}, {"python", 4, Re(R"(^\s*(from [\w.]+ )?import [\w., *()]+( as \w+)?\s*$)", many)},
        {"python", 3, Re(R"(^\s*(if|elif|else|for|while|with|try|except|class)\b[^{;\n]*:\s*(#.*)?$)", many)}, {"python", 2, Re(R"(\bprint\(|\bself\.|\bNone\b|\bTrue\b|\bFalse\b|\belif\b)")},
        {"python", 3, Re(R"(\)\s*\\\s*$|^\s*\w+ = \w+(\.\w+)+\(|\bspark\.|\bdf\.)", many)},
        {"cpp", 6, Re(R"(\bstd::|#include <(iostream|vector|string|map|algorithm|memory)>|\bcout\s*<<|\bcin\s*>>|\btemplate\s*<|\bnullptr\b)")},
        {"cpp", 5, Re(R"(\b(pinMode|digitalWrite|digitalRead|analogRead|Serial\.\w+)\()")}, {"cpp", 3, Re(R"(^\s*(public|private|protected):\s*$)", many)},
        {"c", 4, Re(R"(^\s*#(include|define|ifdef|ifndef)\b)", many)}, {"c", 3, Re(R"(\b(printf|scanf|malloc|strlen)\(|\bint main\()")}, {"c", 1, Re(R"(^\s*(int|char|float|double|void|unsigned) \*?\w+[^\n]*[;{]\s*$)", many)},
        {"csharp", 6, Re(R"(^\s*using System|\bConsole\.(Write|Read)|\bnamespace [\w.]+\s*[;{]?\s*$)", many)}, {"csharp", 2, Re(R"(\b(string|var|bool) \w+ = |\bforeach\b|\{ get; )")},
        {"java", 6, Re(R"(\bSystem\.(out|in)\b|\bpublic static void main|^\s*import java)", many)}, {"java", 3, Re(R"(\b(public|private|protected) (static |final )*(class|void|int|String|boolean|double)\b)")},
        {"typescript", 5, Re(R"(^\s*(export )?(interface|type) \w+[^\n]*[{=]|\b(const|let) \w+: \w+|\): (string|number|boolean|void|Promise<))", many)},
        {"javascript", 4, Re(R"(\bconsole\.(log|error)\(|\bdocument\.\w|\brequire\(|=>\s*[{(\w]|===)")}, {"javascript", 3, Re(R"(^\s*(const|let|var|function|export|async function) \w*)", many)},
        {"go", 7, Re(R"(^\s*package \w+\s*$|\bfmt\.\w+\()", many)}, {"go", 3, Re(R"(^\s*func [\w(]|\w+ := )", many)},
        {"rust", 6, Re(R"(\bfn \w+\(|\blet mut\b|\bprintln!\(|^\s*use (std|crate)::)", many)},
        {"kotlin", 5, Re(R"(\bfun \w+\(|^\s*val \w+)", many)}, {"swift", 4, Re(R"(\bfunc \w+\([^\n]*(->|\{)|^\s*import (SwiftUI|UIKit|Foundation)|\bguard let\b)", many)},
        {"ruby", 4, Re(R"(^\s*def \w+[^:\n]*$|^\s*puts )", many)},
        {"sql", 6, Re(R"(^\s*(select\b[\s\S]+?\bfrom\b|insert into\b|create (table|view|database|index)\b|update \w+ set\b|delete from\b|alter table\b))", any)},
        {"css", 5, Re(R"(^\s*[.#@:\w][^{};\n]*\{\s*(\n\s*)?[\w-]+\s*:[^\n]*;)", many)},
        {"json", 6, Re(R"(^\s*[{\[]\s*("[^"\n]*"\s*:|\{|\[|"))")},
        {"bash", 7, Re(R"(^#!.*\b(ba|z)?sh\b)", many)}, {"bash", 3, Re(R"(^\s*\$? ?(sudo|apt|apt-get|cd|ls|mkdir|echo|git|npm|npx|pip|pip3|docker|chmod|curl|export|source)\b [^(=;]*$)", many)},
        {"powershell", 5, Re(R"(\b(Get|Set|New|Remove|Write|Start|Stop|Import|Invoke)-[A-Z]\w+)")},
        {"matlab", 5, Re(R"(^\s*(clc|clear|close all|hold on|figure)\b[^(]*;?\s*$|\b(linspace|xlabel|ylabel|fprintf|syms)\b|^\s*%[^\n]*$|\.[*/^])", many)},
        {"verilog", 7, Re(R"(^\s*(end)?module\b|\balways\s*@|\b(posedge|negedge)\b|\d+'[bhd][\dA-Fa-f_xz]+)", many)},
        {"vhdl", 7, Re(R"(^\s*(library ieee|entity \w+ is|architecture \w+ of)|\bstd_logic\b)", any)},
        {"asm", 4, Re(R"(^\s*(mov|lea|push|pop|jmp|cmp|lw|sw|addi|li|la|beq|syscall)\b\s*[\w$%\[]*)", any)},
        {"r", 5, Re(R"(^\s*[\w.]+ <- |\blibrary\(\w+\)|%>%)", many)},
        {"yaml", 2, Re(R"(^[\w-]+:( [^\n{;]*)?$\n(\s+(- )?[\w-]+:|\s*- ))", many)},
    };
    const QString part = text.left(20000).replace(QChar::LineSeparator, '\n');
    QHash<QString, int> score;
    for (const Sign &s : signs) {
        auto it = s.re.globalMatch(part);
        for (int n = 0; n < 3 && it.hasNext(); ++n) { it.next(); score[s.id] += n ? 1 : s.weight; }
    }
    // the signs of C are found in C++ too
    if (score.value("cpp")) score["cpp"] += score.take("c");
    if (score.value("typescript")) score["typescript"] += score.take("javascript");
    QString best = "text";
    int most = 2;
    for (const Language &l : kLanguages) if (score.value(l.id) > most) { most = score.value(l.id); best = l.id; }
    return best;
}

static bool wordStart(QChar c) { return c.isLetter() || c == '_' || c == '$' || c == '@'; }
static bool wordPart(QChar c) { return c.isLetterOrNumber() || c == '_' || c == '$'; }

/// Tags, their attributes and the values of those.
static void htmlTokens(const QString &t, QList<Token> &out) {
    static const Re re(R"RE((?<c><!--.*?(?:-->|$))|<[/!?]?(?<t>[A-Za-z][\w:-]*)|[/?]?>)RE", Re::DotMatchesEverythingOption);
    static const Re attr(R"RE((?<a>[A-Za-z_:@][\w:.-]*)(?=\s*=)|(?<v>"[^"]*"|'[^']*'))RE");
    qsizetype inside = -1;
    for (auto it = re.globalMatch(t); it.hasNext();) {
        const auto m = it.next();
        if (m.capturedLength("c")) { out << Token{int(m.capturedStart()), int(m.capturedLength()), Kind::Comment}; continue; }
        if (m.capturedLength("t")) {
            out << Token{int(m.capturedStart("t")), int(m.capturedLength("t")), Kind::Keyword};
            inside = m.capturedEnd();
        } else if (inside >= 0) {
            const QString part = t.mid(inside, m.capturedStart() - inside);
            for (auto a = attr.globalMatch(part); a.hasNext();) {
                const auto x = a.next();
                out << Token{int(inside + x.capturedStart()), int(x.capturedLength()), x.capturedLength("a") ? Kind::Name : Kind::String};
            }
            inside = -1;
        }
    }
}

QList<Token> tokens(const QString &t, const QString &language) {
    QList<Token> out;
    const Language *l = find(language);
    if (!l || language == "text") return out;
    if (language == "html") { htmlTokens(t, out); return out; }
    struct Words { QSet<QString> keywords, control, types; };
    static QHash<QString, Words> sets;
    if (!sets.contains(language)) {
        auto set = [](const char *s) { const QStringList w = QString(s).split(' ', Qt::SkipEmptyParts); return QSet<QString>(w.begin(), w.end()); };
        sets.insert(language, {set(l->keywords), set(l->control), set(l->types)});
    }
    const Words words = sets.value(language);
    const QStringList line = QString(l->line).split(' ', Qt::SkipEmptyParts);
    const QString open = l->open, close = l->close, quotes = l->quotes;
    const bool css = language == "css", python = language == "python", data = language == "json" || language == "yaml";
    const bool hashLines = language == "c" || language == "cpp" || language == "csharp";
    const qsizetype n = t.size();
    auto newline = [&](qsizetype i) { return i >= n || t[i] == '\n' || t[i] == QChar::LineSeparator; };
    auto add = [&](qsizetype from, qsizetype to, Kind k) { if (to > from) out << Token{int(from), int(to - from), k}; };
    auto next = [&](qsizetype i) { while (i < n && (t[i] == ' ' || t[i] == '\t')) ++i; return i < n ? t[i] : QChar(); };
    int braces = 0;
    bool lineStart = true;
    QString before; // the word in front of this one
    for (qsizetype i = 0; i < n;) {
        const QChar c = t[i];
        const bool first = lineStart;
        if (newline(i)) { lineStart = true; ++i; continue; }
        if (c.isSpace()) { ++i; continue; }
        lineStart = false;
        if (!open.isEmpty() && QStringView(t).mid(i).startsWith(open)) {
            const qsizetype e = t.indexOf(close, i + open.size());
            const qsizetype to = e < 0 ? n : e + close.size();
            add(i, to, Kind::Comment);
            i = to;
            continue;
        }
        bool comment = false;
        for (const QString &s : line)
            comment |= QStringView(t).mid(i).startsWith(s) && !(s == "#" && language == "bash" && i > 0 && !t[i - 1].isSpace());
        if (comment) {
            qsizetype to = i;
            while (!newline(to)) ++to;
            add(i, to, Kind::Comment);
            i = to;
            continue;
        }
        if (hashLines && first && c == '#') {
            qsizetype to = i + 1;
            while (to < n && (t[to] == ' ' || t[to].isLetter())) { if (t[to] == ' ' && to > i + 1) break; ++to; }
            add(i, to, Kind::Control);
            i = to;
            if (next(i) == '<') { // #include <file>
                const qsizetype from = t.indexOf('<', i);
                to = from;
                while (!newline(to) && t[to] != '>') ++to;
                if (!newline(to)) ++to;
                add(from, to, Kind::String);
                i = to;
            }
            continue;
        }
        // in MATLAB a ' behind a name turns the matrix
        const bool turned = language == "matlab" && c == '\'' && i > 0 && (wordPart(t[i - 1]) || t[i - 1] == ')' || t[i - 1] == ']');
        if (quotes.contains(c) && !turned) {
            const bool three = python && QStringView(t).mid(i).startsWith(QString(3, c));
            const bool over = three || c == '`'; // goes on over the lines
            qsizetype to = i + (three ? 3 : 1);
            while (to < n) {
                if (!over && newline(to)) break;
                if (t[to] == '\\' && language != "sql" && language != "vhdl" && language != "matlab") { to += 2; continue; }
                if (three ? QStringView(t).mid(to).startsWith(QString(3, c)) : t[to] == c) { to += three ? 3 : 1; break; }
                ++to;
            }
            to = std::min(to, n);
            add(i, to, data && next(to) == ':' ? Kind::Name : Kind::String);
            i = to;
            continue;
        }
        if (c.isDigit() || (c == '.' && i + 1 < n && t[i + 1].isDigit()) || (css && c == '#' && braces > 0)) {
            qsizetype to = i + 1;
            while (to < n && (t[to].isLetterOrNumber() || t[to] == '_' || (t[to] == '.' && to + 1 < n && t[to + 1].isDigit())
                              || (language == "verilog" && t[to] == '\'') || ((t[to] == '+' || t[to] == '-') && t[to - 1].toLower() == 'e' && !t.mid(i, 2).startsWith("0x") && to + 1 < n && t[to + 1].isDigit()))) ++to;
            add(i, to, Kind::Number);
            i = to;
            continue;
        }
        if (wordStart(c) || (css && (c == '-' || c == '.' || c == '#'))) {
            qsizetype to = i + 1;
            while (to < n && (wordPart(t[to]) || (css && t[to] == '-') || (language == "powershell" && t[to] == '-' && to + 1 < n && t[to + 1].isLetter())
                              || (language == "yaml" && t[to] == '-'))) ++to;
            const QString word = t.mid(i, to - i), w = l->anyCase ? word.toLower() : word;
            const QChar then = next(to);
            const bool member = i > 0 && t[i - 1] == '.';
            if (css) {
                if (braces == 0 || c == '@') add(i, to, c == '@' ? Kind::Control : Kind::Type);
                else if (then == ':') add(i, to, Kind::Name);
                else add(i, to, then == '(' ? Kind::Function : Kind::String);
            } else if (language == "yaml" && then == ':') add(i, to, Kind::Name);
            else if (c == '@') add(i, to, Kind::Function);
            else if (!member && words.control.contains(w)) add(i, to, Kind::Control);
            else if (!member && words.keywords.contains(w)) add(i, to, Kind::Keyword);
            else if (!member && words.types.contains(w)) add(i, to, language == "sql" && then == '(' ? Kind::Function : language == "matlab" ? Kind::Function : Kind::Type);
            else if (before == "class" || before == "struct" || before == "interface" || before == "enum" || before == "new" || before == "module" || before == "entity") add(i, to, Kind::Type);
            else if (then == '(' || before == "def" || before == "function" || before == "func" || before == "fn" || before == "fun") add(i, to, Kind::Function);
            else if (!data && language != "asm" && language != "bash") add(i, to, Kind::Name);
            else if (c == '$') add(i, to, Kind::Name);
            before = w;
            i = to;
            continue;
        }
        if (c == '{') ++braces;
        if (c == '}') braces = std::max(0, braces - 1);
        before.clear();
        ++i;
    }
    return out;
}

QColor color(Kind k, bool light) { // Visual Studio Code: Dark+ and Light+
    static const QRgb dark[]{0xff569cd6, 0xffc586c0, 0xffce9178, 0xff6a9955, 0xffb5cea8, 0xffdcdcaa, 0xff4ec9b0, 0xff9cdcfe, 0xffd4d4d4};
    static const QRgb day[]{0xff0000ff, 0xffaf00db, 0xffa31515, 0xff007000, 0xff098658, 0xff795e26, 0xff267f99, 0xff001080, 0xff1f1f1f};
    return QColor::fromRgb((light ? day : dark)[int(k)]);
}

// ---------------------------------------------------------------- in a document

static bool isCode(const QTextBlock &b) { return b.isValid() && b.blockFormat().stringProperty(rich::TagProp) == "pre"; }

namespace {
struct Guess : QTextBlockUserData { QString language; };

class Colours : public QSyntaxHighlighter {
public:
    Colours(QTextDocument *doc, bool day) : QSyntaxHighlighter(doc), light(day) {}
    bool light;

protected:
    void highlightBlock(const QString &text) override {
        const QTextBlock b = currentBlock();
        if (!isCode(b) || text.size() > 100000) return;
        QString language = b.blockFormat().stringProperty(rich::LangProp);
        if (language.isEmpty()) {
            auto *g = new Guess; // not worked out again each time the card is painted
            g->language = language = detect(text);
            setCurrentBlockUserData(g);
        }
        QTextCharFormat plain;
        plain.setForeground(color(Kind::Mark, light));
        setFormat(0, int(text.size()), plain);
        for (const Token &k : tokens(text, language)) {
            QTextCharFormat f;
            f.setForeground(color(k.kind, light));
            setFormat(k.from, k.length, f);
        }
        // what was coloured by hand stays as it is
        for (auto it = b.begin(); !it.atEnd(); ++it)
            if (const QTextFragment fr = it.fragment(); fr.charFormat().hasProperty(QTextFormat::ForegroundBrush))
                setFormat(fr.position() - b.position(), fr.length(), QTextCharFormat());
    }
};
}

static Colours *coloursOf(const QTextDocument *doc) {
    for (QObject *o : doc->children()) if (auto *c = dynamic_cast<Colours *>(o)) return c;
    return nullptr;
}

void dress(QTextDocument *doc, bool light) {
    if (Colours *c = coloursOf(doc)) {
        if (std::exchange(c->light, light) != light) c->rehighlight();
        return;
    }
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next())
        if (isCode(b)) { (new Colours(doc, light))->rehighlight(); return; }
}

QString languageOf(const QTextBlock &b) {
    const QString chosen = b.blockFormat().stringProperty(rich::LangProp);
    if (!chosen.isEmpty()) return chosen;
    const auto *g = dynamic_cast<const Guess *>(b.userData());
    return g ? g->language : detect(b.text());
}

QString textOf(const QTextBlock &b) {
    return rich::plain(b.text()).remove(QChar::ObjectReplacementCharacter).replace(QChar::LineSeparator, '\n').replace(QChar::Nbsp, ' ');
}

static constexpr double kBar = 28, kFoot = 15; // the letters stand low in their lines

/// Code that begins a cell of a table has no room above it there, and so no bar.
static bool hasBar(const QTextBlock &b) {
    const QTextCursor c(b);
    const QTextTable *t = c.currentTable();
    return !t || t->cellAt(c).firstCursorPosition().block() != b;
}

QRectF card(const QTextBlock &b) {
    const QTextDocument *doc = b.document();
    const QRectF r = doc->documentLayout()->blockBoundingRect(b);
    double left = doc->documentMargin(), width = doc->textWidth() - 2 * left;
    if (const QTextTable *t = QTextCursor(b).currentTable(); t || doc->textWidth() <= 0) { left = r.left(); width = r.width(); }
    const double above = hasBar(b) ? kBar - 4 : 0;
    return {left, r.top() - above, width, r.height() + above + (above > 0 ? kFoot : 0)};
}

static QFont small() {
    QFont f = QGuiApplication::font();
    f.setPixelSize(12);
    return f;
}

/// Drawn once in each colour: cards are painted often.
static const QIcon &sign(const QString &name, const QColor &ink) {
    static QHash<QString, QIcon> all;
    const QString key = name + ink.name();
    auto it = all.find(key);
    if (it == all.end()) it = all.insert(key, Theme::get().icon(name, ink));
    return it.value();
}

static QRectF copyButton(const QRectF &card) { return {card.right() - 68, card.top() + 3, 64, kBar - 6}; }
static QRectF languageButton(const QRectF &card, const QString &name) {
    return {card.left() + 4, card.top() + 3, QFontMetricsF(small()).horizontalAdvance(name) + 34, kBar - 6};
}

void paintCards(QPainter *g, const QTextDocument *doc, bool light, bool buttons, const QRectF &exposed) {
    if (!coloursOf(doc)) return;
    const int copied = doc->property("codeCopied").isValid() ? doc->property("codeCopied").toInt() : -1;
    const QColor fill(light ? "#f6f6f8" : "#1e1e1e"), bar(light ? "#e9e9ee" : "#2d2d30"), edge(light ? "#d4d4da" : "#3c3c40"), ink(light ? "#55555c" : "#c8c8cc");
    g->save();
    g->setRenderHint(QPainter::Antialiasing);
    g->setFont(small());
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        if (!isCode(b)) continue;
        const QRectF r = card(b);
        if (!exposed.isNull() && !r.intersects(exposed)) continue;
        g->setPen(Qt::NoPen);
        g->setBrush(fill);
        g->drawRoundedRect(r, 8, 8);
        const bool titled = hasBar(b);
        if (titled) {
            g->save();
            g->setClipRect(QRectF(r.left(), r.top(), r.width(), kBar), Qt::IntersectClip);
            g->setBrush(bar);
            g->drawRoundedRect(r, 8, 8);
            g->restore();
        }
        g->setPen(QPen(edge, 1));
        g->setBrush(Qt::NoBrush);
        g->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        if (!titled) continue;
        const QString name = label(languageOf(b));
        g->setPen(ink);
        const QRectF l = languageButton(r, name);
        g->drawText(l.adjusted(8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, name);
        if (!buttons) continue;
        if (r.width() > l.width() + 90) {
            sign("down", ink).paint(g, QRect(int(l.right()) - 20, int(l.center().y()) - 5, 11, 11));
            const QRectF c = copyButton(r);
            const bool done = b.blockNumber() == copied;
            sign(done ? "check" : "copy", ink).paint(g, QRect(int(c.left()) + 4, int(c.center().y()) - 7, 14, 14));
            g->drawText(c.adjusted(23, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, done ? "Copied" : "Copy");
        } else { // a narrow one: only the sign
            sign("copy", ink).paint(g, QRect(int(r.right()) - 22, int(r.top()) + 7, 14, 14));
        }
    }
    g->restore();
}

Part partAt(const QTextDocument *doc, QPointF at, QTextBlock *block) {
    if (!coloursOf(doc)) return Part::None;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        if (!isCode(b) || !hasBar(b)) continue;
        const QRectF r = card(b);
        if (!QRectF(r.left(), r.top(), r.width(), kBar).contains(at)) continue;
        *block = b;
        const QRectF l = languageButton(r, label(languageOf(b)));
        if (r.width() <= l.width() + 90) return at.x() > r.right() - 28 ? Part::Copy : Part::None;
        if (copyButton(r).contains(at)) return Part::Copy;
        if (l.contains(at)) return Part::Language;
        return Part::None;
    }
    return Part::None;
}

void setCopied(QTextDocument *doc, const QTextBlock &b) { doc->setProperty("codeCopied", b.isValid() ? QVariant(b.blockNumber()) : QVariant()); }

} // namespace sn::code
