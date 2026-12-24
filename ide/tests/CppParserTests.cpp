#include <cstdio>

#include "lgi/common/Lgi.h"
#include "lgi/common/DocView.h"
#include "ParserCommon.h"

static int failures = 0;

static void check(const char *test, LArray<DefnInfo> &symbols, DefnType type,
				  const char *name, bool expected, int line = 0)
{
	bool found = false;
	for (const auto &symbol : symbols)
		if (symbol.Type == type && symbol.Name.Equals(name, false) && (!line || symbol.Line == line))
			found = true;
	if (found != expected)
	{
		std::fprintf(stderr, "%s: %s %s at line %d\n", test,
			expected ? "missing" : "unexpected", name, line);
		failures++;
	}
}

static LArray<DefnInfo> parse(const char *text, int limit = DefnNone)
{
	LAutoWString source(Utf8ToWide(text));
	LArray<DefnInfo> symbols;
	LError error;
	if (!source || !BuildCppDefnList("test.cpp", source, symbols, limit, error))
	{
		std::fprintf(stderr, "Parser failed\n");
		failures++;
	}
	return symbols;
}

int main()
{
	{
		auto symbols = parse("namespace Outer {\nnamespace {\nvoid inside() {}\n}\nvoid after() {}\n}\nvoid outside() {}\n");
		check("anonymous namespace", symbols, DefnFunc, "void Outer::inside()", true, 3);
		check("anonymous namespace", symbols, DefnFunc, "void Outer::after()", true, 5);
		check("anonymous namespace", symbols, DefnFunc, "void outside()", true, 7);
	}
	{
		auto symbols = parse("void function() {\n const int local = 1;\n}\nconst int global = 2;\n");
		check("local constant", symbols, DefnVariable, "local", false);
		check("global constant", symbols, DefnVariable, "global", true, 4);
		auto filtered = parse("const int global = 2;\n", DefnFunc);
		check("definition filter", filtered, DefnVariable, "global", false);
		auto qualified = parse("constexpr const int value = 2;\n");
		int count = 0;
		for (const auto &symbol : qualified)
			if (symbol.Type == DefnVariable && symbol.Name.Equals("value", false))
				count++;
		if (count != 1)
		{
			std::fprintf(stderr, "qualified constant: expected one value, got %d\n", count);
			failures++;
		}
	}
	{
		auto symbols = parse("#if A\nvoid first();\n#elif B\nvoid second();\n#else\nvoid third();\n#endif\nvoid after();\n");
		check("conditional", symbols, DefnFunc, "void first()", true, 2);
		check("conditional", symbols, DefnFunc, "void second()", false);
		check("conditional", symbols, DefnFunc, "void third()", false);
		check("conditional", symbols, DefnFunc, "void after()", true, 8);
	}
	{
		auto symbols = parse(
			"class Outer {\n#if A\n"
			"struct First {};\n#else\n"
			"struct Second { enum Kind { One }; struct Nested {}; void work() {} };\nstruct Third {};\n"
			"#endif\nstruct After {};\n};\nclass Global {};\n");
		check("conditional scopes", symbols, DefnClass, "Outer::First", true, 3);
		check("conditional scopes", symbols, DefnClass, "Outer::Second", true, 5);
		check("conditional scopes", symbols, DefnClass, "Outer::Second::Nested", true, 5);
		check("conditional scopes", symbols, DefnFunc, "void Outer::Second::work()", true, 5);
		check("conditional scopes", symbols, DefnClass, "Outer::Third", true, 6);
		check("conditional scopes", symbols, DefnClass, "Outer::After", true, 8);
		check("conditional scopes", symbols, DefnClass, "Global", true, 10);
	}
	{
		auto symbols = parse("struct Item *make_item() { return nullptr; }\nvoid after();\n");
		check("struct return", symbols, DefnFunc, "struct Item *make_item()", true, 1);
		check("struct return", symbols, DefnClass, "Item*make_item()", false);
		check("struct return", symbols, DefnFunc, "void after()", true, 2);
	}
	{
		auto symbols = parse("class A {\nA() : x(1), y(2) {}\nint x, y;\n};\n");
		check("constructor", symbols, DefnFunc, "A::A()", true, 2);
		check("constructor", symbols, DefnFunc, "A::A() : x(1)", false);
		check("constructor", symbols, DefnFunc, "A::A() : x(1), y(2)", false);
	}
	{
		auto symbols = parse("void f(const char *s = \";)\");\nvoid next();\n");
		check("quoted argument", symbols, DefnFunc, "void f(const char *s = \";)\")", true, 1);
		check("quoted argument", symbols, DefnFunc, "void next()", true, 2);
		auto defaults = parse("void f(const char *s = \")\", int n = 1);\n");
		check("quoted defaults", defaults, DefnFunc, "void f(const char *s = \")\", int n = 1)", true, 1);
		LRange ret, name, args;
		if (!ParseFunction(ret, name, args, "void f(const char *s = \")\")") ||
			ParseFunction(ret, name, args, "void f("))
		{
			std::fprintf(stderr, "Function signature parsing failed\n");
			failures++;
		}
	}
	{
		auto symbols = parse("void f(int x /* ; ) */ = 1);\nvoid next();\n");
		check("comment in argument", symbols, DefnFunc, "void f(int x = 1)", true, 1);
		check("comment in argument", symbols, DefnFunc, "void next()", true, 2);
	}
	{
		auto symbols = parse("template<typename T> class Box {\nvoid put();\n};\n");
		check("class definition", symbols, DefnClass, "Box", true, 1);
		check("class member", symbols, DefnFunc, "void Box::put()", true, 2);
	}
	{
		auto symbols = parse(
			"template<typename T, T Default = (T)-1>\n"
			"class Key { void use(); };\n"
			"template<class T, class U = Box<Box<T>>>\n"
			"struct Nested final : Base { void next(); };\n"
			"template<class T> class Forward;\n"
			"struct Item *make_item() { return nullptr; }\n"
			"template<typename T, T Def = (T)-1> T global(T value);\n"
			"class Methods { template<typename T, T Def = (T)-1> T method(T value); };\n"
			"template<typename T> T simple(T value);\n");
		check("template default", symbols, DefnClass, "Key", true, 2);
		check("template default", symbols, DefnFunc, "void Key::use()", true, 2);
		check("nested template", symbols, DefnClass, "Nested", true, 4);
		check("nested template", symbols, DefnFunc, "void Nested::next()", true, 4);
		check("template forward", symbols, DefnClass, "Forward", false);
		check("struct return after template", symbols, DefnFunc, "struct Item *make_item()", true, 6);
		check("template function", symbols, DefnFunc, "T global(T value)", true, 7);
		check("template member", symbols, DefnFunc, "T Methods::method(T value)", true, 8);
		check("simple template function", symbols, DefnFunc, "template<typename T> T simple(T value)", true, 9);
	}
	{
		auto symbols = parse(
			"class Outer {\n"
			" struct Child // description\n"
			" : Base /* base */ { void work(); };\n"
			" struct\n"
			"#ifdef OPTIONAL\n"
			" LgiClass\n"
			"#endif\n"
			" Job : Base {};\n"
			"};\n"
			"class Follow /* description */ { void f(); };\n");
		check("class comments", symbols, DefnClass, "Outer::Child", true, 2);
		check("class comments", symbols, DefnFunc, "void Outer::Child::work()", true, 3);
		check("class preprocessor", symbols, DefnClass, "Outer::Job", true, 8);
		check("class following", symbols, DefnClass, "Follow", true, 10);
		check("class following", symbols, DefnFunc, "void Follow::f()", true, 10);
	}
	{
		auto symbols = parse(
			"DECLARE_CLASS(MacroClass)\n"
			"struct Container { struct { int value; } member; };\n"
			"void later();\n");
		check("class after macro", symbols, DefnClass, "Container", true, 2);
		check("function after class", symbols, DefnFunc, "void later()", true, 3);
	}
	{
		auto symbols = parse("enum E { One, Two };\ntypedef struct X XAlias;\n", DefnFunc);
		check("enum filter", symbols, DefnEnum, "E", false);
		check("enum filter", symbols, DefnEnumValue, "One", false);
		check("typedef filter", symbols, DefnTypedef, "XAlias", false);
	}
	if (failures)
		std::fprintf(stderr, "%d parser checks failed\n", failures);
	return failures ? 1 : 0;
}
