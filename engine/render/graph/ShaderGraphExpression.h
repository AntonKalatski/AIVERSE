#pragma once
// Shader Graph "expression" node (LivePatch Stage 42): custom shader code in a small, bounded expression
// language, written once and emitted for every backend (GLSL for GL/GLES/Vulkan/WebGL, MSL for Metal).
// The source is parsed into an AST and the compiler emits its own code from it: no user text is copied into a
// shader (identifiers and functions are a closed whitelist, numbers are re-printed), so the node keeps the
// graph's guarantee that project text never reaches shader source.
//
// Values are vec4 like every graph port; scalars are splatted.
//   inputs     a b c d   (the node's inputs, in order; at most 4)
//   constants  numbers (decimal, optional exponent), pi, time
//   operators  + - * / (unary -), parentheses; division and mod are guarded like the graph nodes
//   swizzles   x y z w / r g b a: one letter splats a component, four letters reorder
//   functions  sin cos tan abs sign floor ceil fract sqrt exp exp2 log log2 normalize saturate
//              length dot (-> splatted scalar), min max step pow mod atan2, mix clamp smoothstep,
//              vec4(x) / vec4(x,y,z,w) (component .x of each argument)
// Limits: 2048 source bytes, 512 tokens, nesting depth 24, 256 temporaries (kExpr*).
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::render::graph {

// A node without "expr" passes its first input through (or black without inputs), so catalog-built and
// freshly added editor nodes compile before the author writes code.
inline std::string expressionSource(bool hasExpr, std::string expr, std::size_t inputs) {
    if (hasExpr) return expr;
    return inputs ? "a" : "vec4(0)";
}

inline constexpr std::size_t kExprMaxSource = 2048, kExprMaxTokens = 512, kExprMaxDepth = 24, kExprMaxTemps = 256;

class ShaderExpression {
public:
    // Emits temporaries into `code` and returns the vec4 result name. Throws std::runtime_error on any error.
    static std::string compile(std::string_view src, const std::vector<std::string>& inputs, bool metal, const std::string& prefix,
                               std::string& code) {
        ShaderExpression e(src, inputs, metal, prefix, code);
        e.tokenize();
        const std::string r = e.expr(0);
        if (e.at_ != e.tokens_.size()) e.fail("unexpected '" + e.tokens_[e.at_].text + "'");
        return r;
    }

private:
    struct Token { enum Kind { Number, Name, Sym } kind; std::string text; double value = 0; };
    ShaderExpression(std::string_view src, const std::vector<std::string>& inputs, bool metal, const std::string& prefix, std::string& code)
        : src_(src), inputs_(inputs), metal_(metal), prefix_(prefix), code_(code) {}
    [[noreturn]] void fail(const std::string& why) const { throw std::runtime_error("shader graph: expression: " + why); }

    void tokenize() {
        if (src_.empty() || src_.size() > kExprMaxSource) fail("source must be 1.." + std::to_string(kExprMaxSource) + " bytes");
        std::size_t i = 0;
        while (i < src_.size()) {
            const char c = src_[i];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ++i; continue; }
            if (tokens_.size() >= kExprMaxTokens) fail("too many tokens");
            if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < src_.size() && std::isdigit(static_cast<unsigned char>(src_[i + 1])))) {
                std::size_t j = i;
                while (j < src_.size() && (std::isdigit(static_cast<unsigned char>(src_[j])) || src_[j] == '.')) ++j;
                if (j < src_.size() && (src_[j] == 'e' || src_[j] == 'E')) {
                    ++j;
                    if (j < src_.size() && (src_[j] == '+' || src_[j] == '-')) ++j;
                    while (j < src_.size() && std::isdigit(static_cast<unsigned char>(src_[j]))) ++j;
                }
                const std::string text(src_.substr(i, j - i));
                std::istringstream in(text);
                in.imbue(std::locale::classic());
                double v = 0;
                in >> v;
                if (!in || !in.eof() || !std::isfinite(v) || std::abs(v) > 1000000) fail("bad number '" + text + "'");
                tokens_.push_back({Token::Number, text, v});
                i = j;
            } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                std::size_t j = i;
                while (j < src_.size() && (std::isalnum(static_cast<unsigned char>(src_[j])) || src_[j] == '_')) ++j;
                if (j - i > 32) fail("name too long");
                tokens_.push_back({Token::Name, std::string(src_.substr(i, j - i))});
                i = j;
            } else if (std::string_view("+-*/(),.").find(c) != std::string_view::npos) {
                tokens_.push_back({Token::Sym, std::string(1, c)});
                ++i;
            } else {
                fail("unexpected character");
            }
        }
        if (tokens_.empty()) fail("empty");
    }
    bool peek(const char* s) const { return at_ < tokens_.size() && tokens_[at_].kind == Token::Sym && tokens_[at_].text == s; }
    void expect(const char* s) {
        if (!peek(s)) fail(std::string("expected '") + s + "'");
        ++at_;
    }
    std::string v4() const { return metal_ ? "float4" : "vec4"; }
    // Every AST node becomes one named temporary, so guarded forms never duplicate sub-expressions.
    std::string temp(const std::string& value) {
        if (++temps_ > kExprMaxTemps) fail("too complex");
        const std::string name = prefix_ + "_e" + std::to_string(temps_);
        code_ += v4() + " " + name + " = " + value + ";\n";
        return name;
    }
    std::string num(double v) const {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s << std::fixed << std::setprecision(8) << v;
        return v4() + "(" + s.str() + ")";
    }
    std::string safe(const std::string& x) {
        return temp("mix(" + v4() + "(-1.0)," + v4() + "(1.0),step(" + v4() + "(0.0)," + x + "))*max(abs(" + x + ")," + v4() + "(0.00001))");
    }
    std::string expr(std::size_t depth) {
        if (depth > kExprMaxDepth) fail("nested too deeply");
        std::string l = term(depth);
        while (peek("+") || peek("-")) {
            const bool add = tokens_[at_++].text == "+";
            const std::string r = term(depth);
            l = temp(l + (add ? " + " : " - ") + r);
        }
        return l;
    }
    std::string term(std::size_t depth) {
        std::string l = unary(depth);
        while (peek("*") || peek("/")) {
            const bool mul = tokens_[at_++].text == "*";
            const std::string r = unary(depth);
            l = temp(mul ? l + " * " + r : l + " / " + safe(r));
        }
        return l;
    }
    std::string unary(std::size_t depth) {
        if (peek("-")) { ++at_; return temp("-" + unary(depth + 1)); }
        if (peek("+")) { ++at_; return unary(depth + 1); }
        return postfix(depth);
    }
    std::string postfix(std::size_t depth) {
        std::string e = primary(depth);
        while (peek(".")) {
            ++at_;
            if (at_ >= tokens_.size() || tokens_[at_].kind != Token::Name) fail("swizzle letters expected");
            const std::string mask = tokens_[at_++].text;
            std::string out;
            const bool xyzw = mask.find_first_not_of("xyzw") == std::string::npos;
            const bool rgba = mask.find_first_not_of("rgba") == std::string::npos;
            if ((!xyzw && !rgba) || (mask.size() != 1 && mask.size() != 4)) fail("swizzle is one or four of xyzw / rgba");
            for (char c : mask) out.push_back("xyzw"[std::string_view(xyzw ? "xyzw" : "rgba").find(c)]);
            e = temp(mask.size() == 1 ? v4() + "(" + e + "." + out + ")" : e + "." + out);
        }
        return e;
    }
    std::vector<std::string> args(std::size_t depth) {
        expect("(");
        std::vector<std::string> out;
        if (!peek(")")) {
            out.push_back(expr(depth + 1));
            while (peek(",")) { ++at_; out.push_back(expr(depth + 1)); }
        }
        expect(")");
        return out;
    }
    std::string primary(std::size_t depth) {
        if (at_ >= tokens_.size()) fail("unexpected end");
        const Token t = tokens_[at_++];
        if (t.kind == Token::Number) return temp(num(t.value));
        if (t.kind == Token::Sym) {
            if (t.text != "(") fail("unexpected '" + t.text + "'");
            const std::string e = expr(depth + 1);
            expect(")");
            return e;
        }
        const std::string& n = t.text;
        if (!peek("(")) {
            if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'd') {
                const std::size_t k = std::size_t(n[0] - 'a');
                if (k >= inputs_.size()) fail("input '" + n + "' is not connected");
                return inputs_[k];   // compiler-owned port name of the node's k-th input
            }
            if (n == "pi") return temp(num(3.14159265358979));
            if (n == "time") return temp(v4() + "(sg_time)");
            fail("unknown name '" + n + "'");
        }
        const auto a = args(depth);
        auto need = [&](std::size_t k) { if (a.size() != k) fail(n + " takes " + std::to_string(k) + " argument(s)"); };
        const std::string v = v4();
        if (n == "sin" || n == "cos" || n == "abs" || n == "sign" || n == "floor" || n == "ceil" || n == "fract") { need(1); return temp(n + "(" + a[0] + ")"); }
        if (n == "tan") { need(1); return temp("sin(" + a[0] + ")/" + safe("cos(" + a[0] + ")")); }
        if (n == "sqrt") { need(1); return temp("sqrt(max(" + a[0] + "," + v + "(0.0)))"); }
        if (n == "exp" || n == "exp2") { need(1); return temp(n + "(clamp(" + a[0] + "," + v + "(-80.0)," + v + "(80.0)))"); }
        if (n == "log" || n == "log2") { need(1); return temp(n + "(max(" + a[0] + "," + v + "(0.00001)))"); }
        if (n == "normalize") { need(1); return temp("(" + a[0] + "/max(length(" + a[0] + "),0.00001))"); }
        if (n == "saturate") { need(1); return temp("clamp(" + a[0] + "," + v + "(0.0)," + v + "(1.0))"); }
        if (n == "length") { need(1); return temp(v + "(length(" + a[0] + "))"); }
        if (n == "dot") { need(2); return temp(v + "(dot(" + a[0] + "," + a[1] + "))"); }
        if (n == "min" || n == "max" || n == "step") { need(2); return temp(n + "(" + a[0] + "," + a[1] + ")"); }
        if (n == "pow") {
            need(2);
            return temp("exp(clamp(log(max(abs(" + a[0] + ")," + v + "(0.00001)))*" + a[1] + "," + v + "(-80.0)," + v + "(80.0)))");
        }
        if (n == "mod") { need(2); const auto s = safe(a[1]); return temp(a[0] + "-" + s + "*floor(" + a[0] + "/" + s + ")"); }
        if (n == "atan2") { need(2); return temp(std::string(metal_ ? "atan2" : "atan") + "(" + a[0] + "," + safe(a[1]) + ")"); }
        if (n == "mix" || n == "clamp" || n == "smoothstep") { need(3); return temp(n + "(" + a[0] + "," + a[1] + "," + a[2] + ")"); }
        if (n == "vec4") {
            if (a.size() == 1) return a[0];
            need(4);
            return temp(v + "(" + a[0] + ".x," + a[1] + ".x," + a[2] + ".x," + a[3] + ".x)");
        }
        fail("unknown function '" + n + "'");
    }

    std::string_view src_;
    const std::vector<std::string>& inputs_;
    bool metal_;
    std::string prefix_;
    std::string& code_;
    std::vector<Token> tokens_;
    std::size_t at_ = 0, temps_ = 0;
};

} // namespace aiverse::render::graph
