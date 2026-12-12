/*
 * Copyright (C) 2019-2026 CP Editor contributors
 *
 * This file is part of CP Editor.
 *
 * CP Editor is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Util/Snippets.hpp"
#include <QRegularExpression>

namespace Util
{
namespace
{
struct Expander
{
    QString out;
    QString indent;
    int zeroPos = -1;    // $0 / $(cursor)
    int firstField = -1; // number of the lowest other field seen
    int firstFieldPos = -1;

    void field(int number)
    {
        if (number == 0)
        {
            if (zeroPos < 0)
                zeroPos = out.size();
        }
        else if (firstField < 0 || number < firstField)
        {
            firstField = number;
            firstFieldPos = out.size();
        }
    }

    // Expands content[from, to)
    void run(const QString &s, int from, int to)
    {
        int i = from;
        while (i < to)
        {
            const QChar c = s[i];
            if (c == '\\' && i + 1 < to && (s[i + 1] == '$' || s[i + 1] == '\\' || s[i + 1] == '}'))
            {
                out += s[i + 1];
                i += 2;
                continue;
            }
            if (c == '\n')
            {
                out += '\n';
                out += indent;
                ++i;
                continue;
            }
            if (c == '\r')
            {
                ++i;
                continue;
            }
            if (c != '$' || i + 1 >= to)
            {
                out += c;
                ++i;
                continue;
            }

            const QChar n = s[i + 1];
            if (s.mid(i, 9) == "$(cursor)")
            {
                field(0);
                i += 9;
            }
            else if (n.isDigit())
            {
                int j = i + 1;
                while (j < to && s[j].isDigit())
                    ++j;
                field(s.mid(i + 1, j - i - 1).toInt());
                i = j;
            }
            else if (n == '{')
            {
                // Find the matching brace
                int depth = 0;
                int j = i + 1;
                for (; j < to; ++j)
                {
                    if (s[j] == '\\')
                    {
                        ++j;
                        continue;
                    }
                    if (s[j] == '{')
                        ++depth;
                    else if (s[j] == '}' && --depth == 0)
                        break;
                }
                if (j >= to)
                {
                    out += c;
                    ++i;
                    continue;
                }
                const int innerStart = i + 2;
                const int innerEnd = j;
                int k = innerStart;
                while (k < innerEnd && s[k].isDigit())
                    ++k;
                if (k > innerStart)
                {
                    field(s.mid(innerStart, k - innerStart).toInt());
                    if (k < innerEnd && s[k] == ':')
                        run(s, k + 1, innerEnd); // keep the default text
                }
                // ${VARIABLE...}: Sublime variables are not supported, they become empty
                i = j + 1;
            }
            else if (n.isLetter() || n == '_')
            {
                // $VARIABLE: becomes empty
                int j = i + 1;
                while (j < to && (s[j].isLetterOrNumber() || s[j] == '_'))
                    ++j;
                i = j;
            }
            else
            {
                out += c;
                ++i;
            }
        }
    }
};
} // namespace

ExpandedSnippet expandSnippet(const QString &content, const QString &indent)
{
    Expander e;
    e.indent = indent;
    e.run(content, 0, content.size());
    int cursor = static_cast<int>(e.out.size());
    if (e.zeroPos >= 0)
        cursor = e.zeroPos;
    else if (e.firstFieldPos >= 0)
        cursor = e.firstFieldPos;
    return {e.out, cursor};
}

static QString unescapeXml(QString s)
{
    s.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&apos;", "'");
    return s.replace("&amp;", "&");
}

bool parseSublimeSnippet(const QString &xml, QString *trigger, QString *content)
{
    static const QRegularExpression cdata(R"(<content>\s*<!\[CDATA\[(.*?)\]\]>\s*</content>)",
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression plain(R"(<content>(.*?)</content>)",
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tab(R"(<tabTrigger>\s*(.*?)\s*</tabTrigger>)",
                                        QRegularExpression::DotMatchesEverythingOption);

    QString body;
    auto m = cdata.match(xml);
    if (m.hasMatch())
        body = m.captured(1);
    else
    {
        m = plain.match(xml);
        if (!m.hasMatch())
            return false;
        body = unescapeXml(m.captured(1));
    }

    // CDATA usually starts with a line break and ends with one: Sublime drops them
    if (body.startsWith("\r\n"))
        body.remove(0, 2);
    else if (body.startsWith('\n'))
        body.remove(0, 1);
    while (body.endsWith('\n') || body.endsWith('\r') || body.endsWith(' ') || body.endsWith('\t'))
        body.chop(1);

    *content = std::move(body);
    auto t = tab.match(xml);
    *trigger = t.hasMatch() ? unescapeXml(t.captured(1)) : QString();
    return true;
}

const QStringList &cppCompletionWords()
{
    static const QStringList words = [] {
        QStringList w = QString(
                            // Keywords
                            "alignas alignof and asm auto bool break case catch char char16_t char32_t class const "
                            "const_cast constexpr consteval constinit continue decltype default delete do double "
                            "dynamic_cast else enum explicit export extern false float for friend goto if inline int "
                            "long mutable namespace new noexcept not nullptr operator or override private protected "
                            "public register reinterpret_cast return short signed sizeof static static_assert "
                            "static_cast struct switch template this thread_local throw true try typedef typeid "
                            "typename union unsigned using virtual void volatile wchar_t while xor final concept "
                            "requires co_await co_return co_yield "
                            // Preprocessor
                            "include define ifdef ifndef endif pragma undef "
                            // Types and containers
                            "std string vector array deque list forward_list map multimap unordered_map "
                            "unordered_multimap set multiset unordered_set unordered_multiset stack queue "
                            "priority_queue pair tuple bitset optional variant function size_t int64_t uint64_t "
                            "int32_t uint32_t int8_t uint8_t ptrdiff_t string_view stringstream istringstream "
                            "ostringstream complex valarray numeric_limits greater less greater_equal less_equal "
                            "hash mt19937 mt19937_64 random_device uniform_int_distribution "
                            "uniform_real_distribution chrono steady_clock high_resolution_clock iterator "
                            "reverse_iterator const_iterator tree_order_statistics_node_update "
                            // Functions and members
                            "cin cout cerr clog endl getline ios_base sync_with_stdio tie fixed setprecision setw "
                            "setfill scanf printf puts gets freopen push_back emplace_back pop_back push_front "
                            "emplace_front pop_front emplace push pop top front back begin end rbegin rend cbegin "
                            "cend size empty clear insert erase find count contains lower_bound upper_bound "
                            "equal_range resize reserve assign swap substr length append replace compare at data "
                            "first second make_pair make_tuple get tie sort stable_sort partial_sort nth_element "
                            "reverse rotate unique next_permutation prev_permutation binary_search accumulate "
                            "partial_sum adjacent_difference iota fill fill_n copy copy_if transform for_each "
                            "count_if find_if all_of any_of none_of max_element min_element minmax_element "
                            "max min abs labs llabs fabs sqrt sqrtl cbrt pow powl exp log log2 log10 floor ceil "
                            "round hypot __gcd gcd lcm __builtin_popcount __builtin_popcountll __builtin_clz "
                            "__builtin_clzll __builtin_ctz __builtin_ctzll memset memcpy strlen to_string stoi "
                            "stol stoll stoull stod stold isdigit isalpha isalnum islower isupper tolower toupper "
                            "set_union set_intersection set_difference merge shuffle iter_swap distance advance "
                            "next prev back_inserter inserter move forward make_shared make_unique "
                            // Constants
                            "INT_MAX INT_MIN LLONG_MAX LLONG_MIN UINT_MAX ULLONG_MAX LONG_MAX LONG_MIN DBL_MAX "
                            "EOF NULL M_PI")
                            .split(' ', Qt::SkipEmptyParts);
        w.removeDuplicates();
        w.sort(Qt::CaseInsensitive);
        return w;
    }();
    return words;
}
QList<QPair<QString, QString>> defaultCppSnippets()
{
    return {
        {
            "dfsgraph",
            R"__(vector<bool> vis(${1:n} + 1, false);
function<void(int)> dfs = [&](int u) {
    vis[u] = true;
    for (int v : adj[u])
        if (!vis[v]) dfs(v);
};
dfs(${2:1});
$0)__",
        },
        {
            "dijkstra",
            R"__(vector<long long> dist(${1:n} + 1, LLONG_MAX);
priority_queue<pair<long long, int>, vector<pair<long long, int>>, greater<>> pq;
dist[${2:1}] = 0;
pq.push({0, ${2:1}});
while (!pq.empty()) {
    auto [d, u] = pq.top();
    pq.pop();
    if (d > dist[u]) continue;
    for (auto [v, w] : adj[u]) {
        if (dist[u] + w < dist[v]) {
            dist[v] = dist[u] + w;
            pq.push({dist[v], v});
        }
    }
}
$0)__",
        },
        {
            "sieve",
            R"__(const int MAXN = ${1:1000000};
vector<bool> isPrime(MAXN + 1, true);
isPrime[0] = isPrime[1] = false;
for (int i = 2; 1LL * i * i <= MAXN; i++)
    if (isPrime[i])
        for (int j = i * i; j <= MAXN; j += i) isPrime[j] = false;
$0)__",
        },
        {
            "ncrmod",
            R"__(const int MAXF = ${1:200005};
const long long MODF = 1e9 + 7;
vector<long long> fact(MAXF), inv(MAXF);
long long pw(long long a, long long b) {
    long long r = 1;
    for (a %= MODF; b; b >>= 1, a = a * a % MODF)
        if (b & 1) r = r * a % MODF;
    return r;
}
void initFact() {
    fact[0] = 1;
    for (int i = 1; i < MAXF; i++) fact[i] = fact[i - 1] * i % MODF;
    inv[MAXF - 1] = pw(fact[MAXF - 1], MODF - 2);
    for (int i = MAXF - 1; i > 0; i--) inv[i - 1] = inv[i] * i % MODF;
}
long long nCr(int n, int r) {
    if (r < 0 || r > n) return 0;
    return fact[n] * inv[r] % MODF * inv[n - r] % MODF;
}
$0)__",
        },
        {
            "twopointers",
            R"__(int l = 0;
for (int r = 0; r < ${1:n}; r++) {
    // add a[r]
    while (${2:l <= r && bad}) {
        // remove a[l]
        l++;
    }
    $0
})__",
        },
        {
            "readpairs",
            R"__(vector<pair<int, int>> ${1:p}(${2:n});
for (auto &[x, y] : ${1:p}) cin >> x >> y;
$0)__",
        },
        {
            "testcases",
            R"__(int t;
cin >> t;
while (t--) {
    $0
})__",
        },
        {
            "readn",
            R"__(int n;
cin >> n;
$0)__",
        },
        {
            "readnm",
            R"__(int n, m;
cin >> n >> m;
$0)__",
        },
        {
            "readnk",
            R"__(int n, k;
cin >> n >> k;
$0)__",
        },
        {
            "readab",
            R"__(int a, b;
cin >> a >> b;
$0)__",
        },
        {
            "readarray",
            R"__(int n;
cin >> n;
vector<int> a(n);
for (auto &x : a) cin >> x;
$0)__",
        },
        {
            "readvector",
            R"__(vector<int> ${1:a}(${2:n});
for (auto &x : ${1:a}) cin >> x;
$0)__",
        },
        {
            "readmatrix",
            R"__(int n, m;
cin >> n >> m;
vector<vector<int>> a(n, vector<int>(m));
for (auto &row : a) for (auto &x : row) cin >> x;
$0)__",
        },
        {
            "readstring",
            R"__(string s;
cin >> s;
$0)__",
        },
        {
            "readline",
            R"__(string s;
getline(cin >> ws, s);
$0)__",
        },
        {
            "readgrid",
            R"__(int n, m;
cin >> n >> m;
vector<string> g(n);
for (auto &row : g) cin >> row;
$0)__",
        },
        {
            "readgraph",
            R"__(vector<vector<int>> adj(n + 1);
for (int i = 0; i < m; i++) {
    int u, v;
    cin >> u >> v;
    adj[u].push_back(v);
    adj[v].push_back(u);
}
$0)__",
        },
        {
            "readtree",
            R"__(vector<vector<int>> adj(n + 1);
for (int i = 0; i < n - 1; i++) {
    int u, v;
    cin >> u >> v;
    adj[u].push_back(v);
    adj[v].push_back(u);
}
$0)__",
        },
        {
            "printarray",
            R"__(for (auto &x : ${1:a}) cout << x << ' ';
cout << '\n';
$0)__",
        },
        {"yesno", R"__(cout << (${1:ok} ? "YES" : "NO") << '\n';$0)__"},
        {
            "forloop",
            R"__(for (int ${1:i} = 0; ${1:i} < ${2:n}; ${1:i}++) {
    $0
})__",
        },
        {
            "forreverse",
            R"__(for (int ${1:i} = ${2:n} - 1; ${1:i} >= 0; ${1:i}--) {
    $0
})__",
        },
        {
            "prefixsum",
            R"__(vector<long long> pre(${1:n} + 1, 0);
for (int i = 0; i < ${1:n}; i++) pre[i + 1] = pre[i] + ${2:a}[i];
$0)__",
        },
        {
            "binarysearch",
            R"__(long long lo = ${1:0}, hi = ${2:1e18};
while (lo < hi) {
    long long mid = lo + (hi - lo) / 2;
    if (${3:check}(mid)) hi = mid;
    else lo = mid + 1;
}
$0)__",
        },
        {
            "fastpower",
            R"__(long long binpow(long long a, long long b, long long mod = 1e9 + 7) {
    long long r = 1;
    a %= mod;
    while (b > 0) {
        if (b & 1) r = r * a % mod;
        a = a * a % mod;
        b >>= 1;
    }
    return r;
}
$0)__",
        },
        {"sortall", R"__(sort(${1:a}.begin(), ${1:a}.end());$0)__"},
        {
            "unionfind",
            R"__(struct DSU {
    vector<int> p, sz;
    DSU(int n) : p(n), sz(n, 1) { iota(p.begin(), p.end(), 0); }
    int find(int x) { return p[x] == x ? x : p[x] = find(p[x]); }
    bool unite(int a, int b) {
        a = find(a), b = find(b);
        if (a == b) return false;
        if (sz[a] < sz[b]) swap(a, b);
        p[b] = a;
        sz[a] += sz[b];
        return true;
    }
};
$0)__",
        },
        {
            "bfsgraph",
            R"__(vector<int> dist(${1:n} + 1, -1);
queue<int> q;
q.push(${2:1});
dist[${2:1}] = 0;
while (!q.empty()) {
    int u = q.front();
    q.pop();
    for (int v : adj[u]) {
        if (dist[v] == -1) {
            dist[v] = dist[u] + 1;
            q.push(v);
        }
    }
}
$0)__",
        },
    };
}
} // namespace Util
