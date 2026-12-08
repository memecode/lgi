#include "lgi/common/Lgi.h"
#include "UnitTests.h"
#include "lgi/common/StringClass.h"

class PrivLStringClassTest
{
public:
};

LStringClassTest::LStringClassTest() : UnitTest("LStringClassTest")
{
	d = new PrivLStringClassTest;
}

LStringClassTest::~LStringClassTest()
{
	DeleteObj(d);
}

bool LStringClassTest::Run()
{
	auto StartCount = LString_RefStrCount;

	// Constructor test
	{
		LString a("test");
		LString b = a;
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");

	// Assignment operator test
	{
		LString a("test");
		LString b;
		b = a;
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");

	// Split/Join tests
	{
		const char *Base = "123,456,789";
		LString a(Base);
		if (LString_RefStrCount != StartCount+1) return FAIL(_FL, "RefStrCount mismatch");
		LString::Array b = a.Split(",");
		if (LString_RefStrCount != StartCount+4) return FAIL(_FL, "RefStrCount mismatch");
		LString sep("-");
		if (LString_RefStrCount != StartCount+5) return FAIL(_FL, "RefStrCount mismatch");
		LString c = sep.Join(b);
		if (LString_RefStrCount != StartCount+6) return FAIL(_FL, "RefStrCount mismatch");
		if (c.Get() && stricmp(c.Get(), "123-456-789"))
			return FAIL(_FL, "Joined string incorrect");
		if (b[1].Int() != 456)
			return FAIL(_FL, "Int cast failure");

		LString d(",,123,345,,");
		b = d.SplitDelimit(",", -1, false);
		if (b.Length() != 6)
			return FAIL(_FL, "Wrong token count");

		b = d.SplitDelimit(",", -1, true);
		if (b.Length() != 2)
			return FAIL(_FL, "Wrong token count");

		if (strcmp(Base, a))
			return FAIL(_FL, "Original string modified");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");

	// Path copy and append tests
	{
		LFile::Path p("/one/two");
		if (p.Length() != 2 ||
			!p[0].Equals("one") ||
			!p[1].Equals("two"))
			return FAIL(_FL, "Path split incorrect");

		p += p;
		if (p.Length() != 4 ||
			!p[0].Equals("one") ||
			!p[1].Equals("two") ||
			!p[2].Equals("one") ||
			!p[3].Equals("two"))
			return FAIL(_FL, "Path self append incorrect");
	}
	
	// C string assignment / cast testing
	{
		const char *cstr = "Test";
		LString a;
		a = cstr;
		if (_stricmp(cstr, a))
			return FAIL(_FL, "C String assignment failed");
		if (strcmp(cstr, a))
			return FAIL(_FL, "Original string modified");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");
	
	// Upper / lower case conversion
	{
		const char *cstr = "Test";
		LString a = cstr, b;
		b = a.Lower();
		if (strcmp(a, "Test") != 0 ||
			strcmp(b, "test"))
			return FAIL(_FL, "Lower failed");

		b = a.Upper();
		if (strcmp(a, "Test") != 0 ||
			strcmp(b, "TEST"))
			return FAIL(_FL, "Upper failed");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");
	
	// Find testing
	{
		LString a("This is a test string");
		LString b; // Empty
		if (a.Find("asdasdwer") >= 0)
			return FAIL(_FL, "Find failed");
		if (a.Find(NULL) >= 0)
			return FAIL(_FL, "Find failed");
		if (b.Find(NULL) >= 0)
			return FAIL(_FL, "Find failed");
		if (b.Find("Asdwegewr") >= 0)
			return FAIL(_FL, "Find failed");
		if (a.Find("This") != 0)
			return FAIL(_FL, "Find failed");
		if (a.Find("test") != 10)
			return FAIL(_FL, "Find failed");
		if (a.Find("string") != 15)
			return FAIL(_FL, "Find failed");
		if (a.Find("is") != 2)
			return FAIL(_FL, "Find failed");
		if (a.RFind("is") != 5)
			return FAIL(_FL, "RFind failed");
		if (a.RFind("string") != 15)
			return FAIL(_FL, "RFind failed");
		if (a.RFind(NULL) >= 0)
			return FAIL(_FL, "RFind failed");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");
	
	// Prefix and suffix testing
	{
		const LString Text("Test string"), Null, Empty(""), Longer("Test string extra");
		if (!Text.StartsWith("Test") || !Text.EndsWith("string") ||
			!Text.StartsWith(Text) || !Text.EndsWith(Text) ||
			Text.StartsWith("test") || Text.EndsWith("String") ||
			Text.StartsWith("string") || Text.EndsWith("Test") ||
			Text.StartsWith(Longer) || Text.EndsWith(Longer))
			return FAIL(_FL, "Prefix or suffix comparison failed");
		for (auto &Value: {Text, Null, Empty})
			if (!Value.StartsWith(Null) || !Value.EndsWith(Null) ||
				!Value.StartsWith(Empty) || !Value.EndsWith(Empty))
				return FAIL(_FL, "Empty prefix or suffix failed");
		if (Null.StartsWith(Text) || Null.EndsWith(Text) ||
			Empty.StartsWith(Text) || Empty.EndsWith(Text))
			return FAIL(_FL, "Empty string matched a nonempty prefix or suffix");
		const LString Binary("a\0b", 3), Prefix("a\0", 2), Suffix("\0b", 2);
		if (!Binary.StartsWith(Prefix) || !Binary.EndsWith(Suffix) ||
			Binary.StartsWith(LString("a\0c", 3)) || Binary.EndsWith(LString("x\0b", 3)))
			return FAIL(_FL, "Binary prefix or suffix comparison failed");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");

	// Substring testing
	{
		const char *Base = "This is a test string";
		LString a(Base);
		int b;
		b = a(5);
		if (b != 'i')
			return FAIL(_FL, "Char substring failed");
		b = a(-1);
		if (b != 'g')
			return FAIL(_FL, "Char substring failed");
		LString c;
		c = a(5, 7);
		if (_stricmp(c, "is"))
			return FAIL(_FL, "Range substring failed");
		if (strcmp(Base, a))
			return FAIL(_FL, "Original string modified");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");
	
	// Whitespace strip testing
	{
		const char *Base = "  \ta test. \t\r\n";
		LString a(Base);
		if (_stricmp(a.Strip(), "a test."))
			return FAIL(_FL, "Strip whitespace failed.");
		if (_stricmp(a.LStrip(), "a test. \t\r\n"))
			return FAIL(_FL, "Strip whitespace failed.");
		if (_stricmp(a.RStrip(), "  \ta test."))
			return FAIL(_FL, "Strip whitespace failed.");
		if (strcmp(Base, a))
			return FAIL(_FL, "Original string modified");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");

	// Concatenation tests
	{
		const char *Base1 = "This is the first part. ";
		const char *Base2 = "This is the 2nd part.";
		LString a(Base1);
		LString b(Base2);
		LString c;
		c = a + b;
		if (strcmp(c, "This is the first part. This is the 2nd part."))
			return FAIL(_FL, "Concat string incorrect");

		LString d(Base1);
		d += b;
		if (strcmp(d, "This is the first part. This is the 2nd part."))
			return FAIL(_FL, "Concat string incorrect");
		
		if (strcmp(Base1, a))
			return FAIL(_FL, "Original string modified");
		if (strcmp(Base2, b))
			return FAIL(_FL, "Original string modified");
	}
	if (LString_RefStrCount != StartCount) return FAIL(_FL, "RefStrCount mismatch");

	return true;
}
