#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "lgi/common/Lgi.h"
#include "lgi/common/DocView.h"
#include "ParserCommon.h"

int main(int argc, char **argv)
{
	if (argc != 2)
	{
		std::cerr << "Usage: cpp-parser-harness <source-file>\n";
		return 2;
	}

	std::ifstream input(argv[1], std::ios::binary);
	if (!input)
	{
		std::cerr << "Cannot open " << argv[1] << "\n";
		return 2;
	}
	std::string text((std::istreambuf_iterator<char>(input)), {});
	if (input.bad())
	{
		std::cerr << "Cannot read " << argv[1] << "\n";
		return 2;
	}
	if (text.find('\0') != std::string::npos)
	{
		std::cerr << "Source contains an embedded NUL: " << argv[1] << "\n";
		return 2;
	}
	if (text.empty())
		return 0;

	LAutoWString source(Utf8ToWide(text.c_str(), text.size()));
	if (!source)
	{
		std::cerr << "Cannot convert source to wide characters: " << argv[1] << "\n";
		return 2;
	}
	LArray<DefnInfo> symbols;
	LError error;
	if (!BuildCppDefnList(argv[1], source, symbols, DefnNone, error))
	{
		std::cerr << "Parser failed: " << argv[1] << "\n";
		return 1;
	}
	for (const auto &symbol : symbols)
		std::cout << symbol.Line << '\t' << toString(symbol.Type) << '\t'
				  << (symbol.Name ? symbol.Name.Get() : "") << '\n';
	return 0;
}
