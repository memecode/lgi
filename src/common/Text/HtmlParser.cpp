#include "lgi/common/Lgi.h"
#include "lgi/common/DocView.h"
#include "lgi/common/HtmlCommon.h"
#include "lgi/common/HtmlParser.h"
#include "lgi/common/Unicode.h"
#include "lgi/common/Charset.h"

#define FEATURE_REATTACH_ELEMENTS		1
#define IsBlock(d)						((d) == LCss::DispBlock)
#define MAX_PARSE_ERROR_NOTES			32

char *LHtmlParser::NextTag(char *s)
{
	while (s && *s)
	{
		char *n = strchr(s, '<');
		if (n)
		{
			if (!n[1])
				return NULL;

			if (IsAlpha(n[1]) || strchr("!/", n[1]) || n[1] == '?')
			{
				return n;
			}

			s = n + 1;
		}
		else break;
	}

	return 0;
}

LHtmlElement *LHtmlParser::GetOpenTag(const char *Tag)
{
	if (Tag)
	{
		bool CrossedTable = false;
		for (int i=(int)OpenTags.Length()-1; i>=0; i--)
		{
			LHtmlElement *t = OpenTags[i];
			if (t->Tag)
			{
				if (_stricmp(t->Tag, Tag) == 0)
				{
					// Inline tags don't close across an unclosed table, but
					// block tags (e.g. blockquote) do, otherwise the following
					// content ends up nested inside the unclosed table cell.
					if (CrossedTable && !IsBlock(t->Display()))
						return 0;
					return t;
				}

				if (_stricmp(t->Tag, "table") == 0)
					CrossedTable = true;
			}
		}
	}

	return 0;
}

void LHtmlParser::SkipNonDisplay(char *&s)
{
	while (*s)
	{
		SkipWhiteSpace(s);

		if (s[0] == '<' &&
			s[1] == '!' &&
			s[2] == '-' &&
			s[3] == '-')
		{
			s += 4;
			char *e = strstr(s, "-->");
			if (e)
				s = e + 3;
			else
			{
				s += strlen(s);
				break;
			}
		}
		else break;
	}
}

char16 *LHtmlParser::DecodeEntities(const char *s, ssize_t len)
{
	char16 buf[256];
	char16 *o = buf;
	const char *end = s + len;
	LStringPipe p(256);

	for (const char *i = s; i < end; )
	{
		if (o - buf > CountOf(buf) - 32)
		{
			// We are getting near the end of the buffer...
			// push existing data into the LStringPipe and
			// reset the output ptr.
			p.Write(buf, (o - buf) * sizeof(*o) );
			o = buf;
		}
		
		switch (*i)
		{
			case '&':
			{
				i++;
				
				if (*i == '#')
				{
					// Unicode Number
					char n[32] = "", *p = n;
					char16 Ch;
					
					i++;
					
					if (*i == 'x' || *i == 'X')
					{
						// Hex number
						i++;
						while (	*i &&
								(
									IsDigit(*i) ||
									(*i >= 'A' && *i <= 'F') ||
									(*i >= 'a' && *i <= 'f')
								) &&
								(p - n) < 31)
						{
							*p++ = *i++;
						}
						*p++ = 0;
						Ch = static_cast<char16>(Atoi(n, 16));
					}
					else
					{
						// Decimal number
						while (*i && IsDigit(*i) && (p - n) < 31)
						{
							*p++ = *i++;
						}
						*p++ = 0;
						Ch = static_cast<char16>(Atoi(n));
					}
					
					if (Ch)
						*o++ = Ch;
					
					if (*i && *i != ';')
						i--;
				}
				else
				{
					// Named Char
					const char *e = i;
					while (*e && IsAlpha(*e) && *e != ';')
					{
						e++;
					}
					
					LAutoWString Var(Utf8ToWide(i, e-i));
					uint32_t Char = LHtmlStatic::Inst->VarMap.Find(Var);
					if (Char)
					{
						*o++ = Char;
						i = e;
					}
					else
					{
						i--;
						*o++ = *i;
					}
				}
				break;
			}
			case '\r':
			{
				break;
			}
			case ' ':
			case '\t':
			case '\n':
			{
				*o++ = *i;
				break;
			}
			default:
			{
				// Normal char
				*o++ = *i;
				break;
			}
		}

		if (*i) i++;
		else break;
	}
	*o = 0;
	
	if (p.GetSize() > 0)
	{
		// Long string mode... use the LStringPipe
		p.Write(buf, (o - buf) * sizeof(*o));
		return p.NewStrW();
	}
	
	return NewStrW(buf, o - buf);
}

char *LHtmlParser::ParsePropValue(char *s, char16 *&Value)
{
	Value = nullptr;
	if (s)
	{
		if (IsQuote(*s))
		{
			char Delim = *s++;
			char *Start = s;

			while (*s && *s != Delim)
			{
				if
				(
					*s == '>'
					||
					(*s == '<' && IsAlpha(s[1]))
				)
				{
					// In the case where there is no closing quote delimiter and the parser starts hitting
					// elements again... it should exit out of this loop right?
					LgiTrace("%s:%i - stray bracket at %i\n", _FL, (int)(s - Start));
					// break;
				}

				s++;
			}
			Value = DecodeEntities(Start, s - Start);
			if (IsQuote(*s))
				s++;
		}
		else
		{
			char *Start = s;
			while (*s && !IsWhite(*s) && *s != '>')
				s++;
			Value = DecodeEntities(Start, s - Start);
		}

		if (Value && View && View->GetEnv())
		{
			while (true)
			{
				auto Start = Strstr(Value, L"<?");
				if (!Start)
					break;

				auto End = Strstr(Start + 2, L"?>");
				if (!End)
					break;

				auto Code = LString(Start + 2, End - Start - 2).Strip();
				auto Result = View->GetEnv()->OnDynamicContent(View, Code);
				auto NewValue = LString(Value, Start - Value) +
					Result +
					LString(End + 2);
				DeleteArray(Value);
				Value = Utf8ToWide(NewValue);
			}
		}
	}

	return s;
}

char *LHtmlParser::ParseName(char *s, char **Name)
{
	LAutoString a;
	s = ParseName(s, a);
	if (Name)
		*Name = a.Release();
	return s;
}

char *LHtmlParser::ParseName(char *s, LAutoString &Name)
{
	SkipWhiteSpace(s);

	if (*s == '\"' || *s == '\'')
	{
		// This is a legal start char for a name string.
		return s;

		/*
		char delim = *s++;
		char* Start = s;
		while (*s && *s != delim)
		{
			if (s[0] == '\\' && s[1] == delim)
				s += 2; // Is that ok?
			else
				s++;
		}

		ssize_t Len = s - Start;
		if(Len > 0)
			Name.Reset(NewStr(Start, Len));

		if (*s == delim)
			s++;
		*/
	}
	else
	{
		char* Start = s;
		auto Inc = "!-:"; // I'm removing these \"\' because they really aren't appropriate for a name string...
						  // Also removing ':' because if the CSS leaks into the HTML parsing we should detect that
						  // and stop parsing the name. e.g.:
						  //		<td style="width:90%" border-collapse: collapse;">
		while (*s && (IsAlpha(*s) || strchr(Inc, *s) || IsDigit(*s)))
			s++;

		ssize_t Len = s - Start;
		if(Len > 0)
			Name.Reset(NewStr(Start, Len));
	}
	
	return s;
}

char *LHtmlParser::ParsePropList(char *s, LHtmlElement *Obj, bool &Closed)
{
	while (s && *s)
	{
		while (*s && IsWhite(*s))
			s++;
		
		if (*s == '/')
		{
			Closed = true;
			s++;
		}
		if (*s == '>' || !*s)
			break;

		// get name
		char *Name = NULL;
		char *n = ParseName(s, &Name);
		if (!n || !*n)
			break;
		if (n == s)
			// Don't get stuck...
			s = ++n;
		else
			s = n;

		while (*s && IsWhite(*s))
			s++;

		if (IsQuote(*s))
		{
			// This isn't legal but shows up in HTML regularly enough to special case it.
			// Generally looks like a missing '=' between the attribute name and the value.

			// Have a peek at the content AFTER the quote to see what to do?
			// - Could be attribute content, CSS etc...
			// - Could be an end tag marker...
			// - Even something else entirely?
			auto after = s + 1;
			while (IsWhite(*after))
				after++;
			
			if (strchr("</>=", *after))
			{
				// looks like tag delimiters, so just ignore the quote...
				s++;
			}
			else if (IsQuote(*after))
			{
				// 2 quotes together is an empty string?
				s = after + 1; // skip
			}
			else
			{
				// Some sort of attribute value: a name, a colour '#000000', a number etc.
				OnParseError(_FL, "Attribute value '%.20s' has no name.", s);
				goto ProcessAttrValue;
			}
		}
		else if (*s == ':')
		{
			// This happens when CSS leaks into the HTML, e.g.:
			//	<td style="width:90%" border-collapse: collapse;">
			while (*s && *s != '/' && *s != '>')
				s++;
		}
		else if (*s == '=')
		{
			// get value
			s++;
			ProcessAttrValue:
			while (IsWhite(*s))
				s++;

			char16 *Value = 0;
			s = ParsePropValue(s, Value);

			if (Name && Value && *Value)
				Obj->Set(Name, Value);

			DeleteArray(Value);
		}

		DeleteArray(Name);

		while (*s && IsWhite(*s))
			s++;
		if (!*s || *s == '<')
			return s;
		if (*s == '>' || *s == '/')
			break;

	}

	if (*s == '/')
		s++;
	if (*s == '>')
		s++;

	return s;
}

LHtmlElemInfo *LHtmlParser::GetTagInfo(const char *Tag)
{
	LAssert(LHtmlStatic::Inst != NULL);
	return LHtmlStatic::Inst->GetTagInfo(Tag);
}

void LHtmlParser::OnParseError(const char *file, int line, const char *fmt, ...)
{
	LString msg;
	va_list arg;
	va_start(arg, fmt);
	msg.Printf(arg, fmt);
	va_end(arg);

	if (!Error)
	{
		// Keep the first error, it's the most likely to be useful.
		Error.Set(LErrorInvalidParam, msg);
		Error.SetSource(file, line);
	}
	else if (Error.DevNotes.Length() < MAX_PARSE_ERROR_NOTES)
	{
		Error.AddNote(file, line, "%s", msg.Get());
	}
}

void DumpDomTree(LHtmlElement *e, int Depth = 0)
{
	LString Sp = LString(" ") * (Depth << 1);
	LgiTrace("%s%s (%p,%p)\n", Sp.Get(), e->Tag.Get(), e, e->Parent);
	for (unsigned i=0; i<e->Children.Length(); i++)
	{
		DumpDomTree(e->Children[i], Depth+1);
	}
}

bool LHtmlParser::Parse(LHtmlElement *Root, const char *Doc)
{
	/*
	if (Doc)
	{
		LFile f("c:\\tmp\\parser.html", O_WRITE);
		f.SetSize(0);
		f.Write(Doc, strlen(Doc));
	}
	*/

	Error.Empty();
	SourceData.Empty();
	CurrentSrc = Doc;
	OpenTags.Length(0);
	ParseHtml(Root, (char*)Doc, 0);
	
	// DumpDomTree(Root);
	
	if (CurrentSrc)
		SourceData.Write(CurrentSrc, strlen(CurrentSrc));	
	Source.Reset(SourceData.NewStr());
	return !Error;
}

char *LHtmlParser::ParseHtml(LHtmlElement *Elem, char *Doc, int Depth, bool InPreTag, bool *BackOut)
{
	#if CRASH_TRACE
	LgiTrace("::ParseHtml Doc='%.10s'\n", Doc);
	#endif

	if (Depth >= 500)
	{
		// Bail
		return Doc + strlen(Doc);
	}

	bool IsFirst = true;
	// Index of the first fallback child of a loaded <iframe>, or -1
	ssize_t IFrameFallbackStart = -1;
	for (char *s=Doc; s && *s; )
	{
		char *StartTag = s;

		if (*s == '<')
		{
			if (s[1] == '?')
			{
				// Dynamic content
				
				// Write out the document before the dynamic section
				if (s > CurrentSrc)
				{
					SourceData.Write(CurrentSrc, s - CurrentSrc);
				}
				
				// Process dynamic section
				s += 2;
				while (*s && IsWhite(*s))
					s++;

				if (_strnicmp(s, "xml:namespace", 13) == 0)
				{
					// Ignore Outlook generated HTML tag
					char *e = strchr(s, '/');
					while (e)
					{
						if (e[1] == '>'
							||
							(e[1] == '?' && e[2] == '>'))
						{
							if (e[1] == '?')
								s = e + 3;
							else
								s = e + 2;
							break;
						}

						e = strchr(e + 1, '/');
					}

					if (!e)
						OnParseError(_FL, "Unterminated xml:namespace tag.");
				}
				else
				{
					char *Start = s;
					while (*s && (!(s[0] == '?' && s[1] == '>')))
					{
						if (IsQuote(*s))
						{
							char delim = *s++;
							s = strchr(s, delim);
							if (s)
								s++;
							else
								break;
						}
						else s++;
					}

					if (s)
					{
						if (s[0] == '?' &&
							s[1] == '>' &&
							View && View->GetEnv())
						{
							char *e = s - 1;
							while (e > Start && IsWhite(*e))
								e--;
							e++;
							
							LString Code(Start, e - Start);
							if (Code)
							{
								auto Result = View->GetEnv()->OnDynamicContent(View, Code);
								if (Result)
								{
									// Save the dynamic code to the source pipe
									SourceData.Write(Result);
									
									// Create some new elements based on the dynamically generated string
									auto p = Result.Get();
									do
									{
										if (auto c = CreateElement(Elem))
											p = ParseHtml(c, p, Depth + 1, InPreTag);
										else
											break;
									}
									while (ValidStr(p));
								}
							}

							s += 2;
						}
					}
				}
				
				// Move current position to after the dynamic section
				CurrentSrc = s;
			}
			else if (s[1] == '!' &&
					s[2] == '-' &&
					s[3] == '-')
			{
				// Comment
				s = strstr(s, "-->");
				if (s) s += 3;
			}
			else if (s[1] == '!' &&
					s[2] == '[')
			{
				// Parse conditional...
				char *StartTag = s;
				s += 3;
				char *Cond = 0;
				s = ParseName(s, &Cond);
				if (!Cond)
				{
					while (*s && *s != ']')
						s++;
					if (*s == ']') s++;
					if (*s == '>') s++;
					return s;
				}

				bool IsEndIf = false;
				if (!_stricmp(Cond, "if"))
				{
					if (!IsFirst)
					{
						DeleteArray(Cond);
						s = StartTag;
						goto DoChildTag;
					}

					Elem->TagId = CONDITIONAL;
					SkipWhiteSpace(s);
					char *Start = s;
					while (*s && *s != ']')
						s++;
					Elem->Condition.Reset(NewStr(Start, s-Start));
					Elem->Tag.Reset(NewStr("[if]"));
					Elem->Info = GetTagInfo(Elem->Tag);
					
					if (!EvaluateCondition(Elem->Condition))
						Elem->Display(LCss::DispNone);
					else
						Elem->Display(LCss::DispInline);
					
					OpenTags.Add(Elem);
				}
				else if (!_stricmp(Cond, "endif"))
				{
					LHtmlElement *MatchingIf = NULL;
					for (int i = (int)OpenTags.Length()-1; i>=0; i--)
					{
						LHtmlElement *e = OpenTags[i];
						if (e->TagId == CONDITIONAL &&
							e->Tag &&
							!_stricmp(e->Tag, "[if]"))
						{
							MatchingIf = e;
							break;
						}
					}
					if (MatchingIf)
					{
						MatchingIf->WasClosed = true;
						IsEndIf = true;
						OpenTags.Delete(MatchingIf);
					}
				}
				DeleteArray(Cond);
				while (*s && *s != '>')
					s++;
				if (*s == '>')
					s++;
				if (IsEndIf)
					return s;
			}
			else if (s[1] == '!')
			{
				s += 2;
				s = strchr(s, '>');
				if (s)
					s++;
				else
					return NULL;
			}
			else if (IsAlpha(s[1]))
			{
				// Start tag
				if (Elem->Parent && IsFirst)
				{
					// My tag
					s = ParseName(++s, Elem->Tag);
					if (!Elem->Tag)
					{
					    if (BackOut)
						    *BackOut = true;
						return s;
					}

					bool TagClosed = false;
					s = ParsePropList(s, Elem, TagClosed);
					
					#if 0 // _DEBUG
					int Depth = 0;
					for (LHtmlElement *ep = Elem; ep; ep=ep->Parent)
					{
						Depth++;
					}
					char Sp[256];
					Depth<<=1;
					memset(Sp, ' ', Depth);
					Sp[Depth] = 0;
					LgiTrace("%s%s (this=%p, parent=%p)\n", Sp, Elem->Tag, Elem, Elem->Parent);
					#endif
					
					bool AlreadyOpen = false;
					Elem->Info = GetTagInfo(Elem->Tag);
					if (Elem->Info)
					{
						if (Elem->Info->Flags & LHtmlElemInfo::TI_SINGLETON)
						{
							// Do singleton check... we don't want nested BODY or HEAD tags...
							for (int i = (int)OpenTags.Length() - 1; i >= 0; i--)
							{
								LHtmlElement *e = OpenTags[i];
								
								if (e->TagId == TAG_IFRAME)
								{
									// In the case of IFRAMEs... don't consider the parent document.
									break;
								}

								if (e->Tag &&
									!_stricmp(e->Tag, Elem->Tag))
								{
									AlreadyOpen = true;
									
									#if 0 // This dumps the tags in the list
									it = OpenTags.Start();
									LgiTrace("Open tags:\n");
									for (LHtmlElement *e = *it; e; e = *++it)
									{
										LAutoString a = e->DescribeElement();
										LgiTrace("\t%s\n", a.Get());
									}
									#endif
									break;
								}
							}
						}
					
						Elem->TagId = Elem->Info->Id;
						
						auto Dsp = TestFlag
							(
								Elem->Info->Flags,
								LHtmlElemInfo::TI_BLOCK
							)
							||
							(
								Elem->Tag
								&&
								Elem->Tag[0] == '!'
							)
							?
							LCss::DispBlock
							:
							LCss::DispInline;
						
						Elem->Display(Dsp);
						if (Elem->TagId == TAG_PRE)
						{
							InPreTag = true;
						}
						if (Elem->TagId == TAG_META)
						{
							LAutoString Cs;

							const char *s;
							if (Elem->Get("http-equiv", s) &&
								_stricmp(s, "Content-Type") == 0)
							{
								const char *ContentType;
								if (Elem->Get("content", ContentType))
								{
									char *CharSet = stristr(ContentType, "charset=");
									if (CharSet)
									{
										char16 *cs = NULL;
										ParsePropValue(CharSet + 8, cs);
										Cs.Reset(WideToUtf8(cs));
										DeleteArray(cs);
									}
								}
							}

							if (Elem->Get("name", s) && _stricmp(s, "charset") == 0 && Elem->Get("content", s))
							{
								Cs.Reset(NewStr(s));
							}
							else if (Elem->Get("charset", s))
							{
								Cs.Reset(NewStr(s));
							}

							if (Cs)
							{
								if (Cs &&
									_stricmp(Cs, "utf-16") != 0 &&
									_stricmp(Cs, "utf-32") != 0 &&
									LGetCsInfo(Cs))
								{
									DocCharSet = Cs;
								}
							}
						}
					}
					
					if (IsBlock(Elem->Display()) || Elem->TagId == TAG_BR)
					{
						SkipNonDisplay(s);
					}
					
					Elem->SetStyle();

					if (Elem->IsTable())
					{
						if (Elem->Parent->IsTable())
						{
							// Um no...
							if (BackOut)
							{
								auto l = OpenTags.Length() ? OpenTags.Last() : nullptr;
								if (l && l->IsTable())
									CloseTag(l);

								*BackOut = true;
								return StartTag;
							}
						}
					}
					else switch (Elem->TagId)
					{
						default: break;
						case TAG_SCRIPT:
						{
							char *End = stristr(s, "</script>");
							if (End)
							{
								if (View && View->GetEnv())
								{
									*End = 0;
									LVariant Lang, Type;
									Elem->GetValue("language", Lang);
									Elem->GetValue("type", Type);
									View->GetEnv()->OnCompileScript(View, s, Lang.Str(), Type.Str());
									*End = '<';
								}
								else
								{
									Elem->Txt.Reset(Utf8ToWide(s, End - s));
								}

								s = End;
							}
							break;
						}
						case TAG_STYLE:
						{
							char *End = stristr(s, "</style>");
							if (!End)
							{
								// wtf? Better come up with a plan b...
								for (End = s; *End; End++)
								{
									if (End[0] == '<' && IsAlpha(End[1]))
										break;
								}
							}
							if (End)
							{
								if (View)
								{
									LAutoString Css(NewStr(s, End - s));
									if (Css)
									{
										View->OnAddStyle("text/css", Css);
									}
								}

								s = End;
							}
							else
							{
								// It might be better to let the style bleed into the 
								// layout rather than miss the rest of the document?
								return s;
							}
							break;
						}
					}
					
					if (AlreadyOpen ||
						TagClosed ||
						Elem->Info->NeverCloses())
					{
						return s;
					}

					#if FEATURE_REATTACH_ELEMENTS
					if (Elem->Info->Reattach)
					{
						LArray<int> ParentTags;
						bool CloseExisting = false;
						switch (Elem->TagId)
						{
							case TAG_LI:
							{
								ParentTags.Add(TAG_OL);
								ParentTags.Add(TAG_UL);
								break;
							}
							case TAG_HEAD:
							{
								ParentTags.Add(TAG_HTML);
								break;
							}
							case TAG_BODY:
							{
								ParentTags.Add(TAG_HTML);
								break;
							}
							case TAG_TBODY:
							{
								ParentTags.Add(TAG_TABLE);
								CloseExisting = true;
								break;
							}
							case TAG_TR:
							{
								ParentTags.Add(TAG_TBODY);
								ParentTags.Add(TAG_TABLE);
								CloseExisting = true;
								break;
							}
							case TAG_TD:
							case TAG_TH:
							{
								ParentTags.Add(TAG_TR);
								CloseExisting = true;
								break;
							}
							default:
								break;
						}

						if (CloseExisting)
						{
							LHtmlElement *p;
							for (int TagIdx = (int)OpenTags.Length()-1;
								TagIdx >= 0 && (p = OpenTags[TagIdx]) && !p->IsTable();
								TagIdx--)
							{
								if (p->TagId == Elem->TagId)
								{
									CloseTag(p);
									break;
								}
							}
						}
												
						bool Reattach = !ParentTags.HasItem(Elem->Parent->TagId);						
						if (Reattach)
						{
							if (Elem->TagId == TAG_HEAD)
							{
								// Ignore it..
								return s;
							}
							else
							{
								LHtmlElement *Parent = NULL;
								for (int TagIdx = (int)OpenTags.Length()-1; TagIdx >= 0; TagIdx--)
								{
									LHtmlElement *t = OpenTags[TagIdx];
									if (t->TagId && ParentTags.HasItem(t->TagId))
									{
										Parent = t;
										break;
									}

									if (t->IsTable())
										break;
								}

								if (Parent)
								{
									// Reattach to the right parent.
									#if 0
									auto IsOpen = OpenTags.IndexOf(Elem->Parent);
									LgiTrace("Reattaching '%s'(%p) to '%s'(%p) (Old=%s  %i)\n",
										Elem->Tag.Get(), Elem, Parent->Tag.Get(), Parent,
										Elem->Parent->Tag.Get(),
										IsOpen);
									#endif
									
									Parent->Attach(Elem);
								}
								else
								{
									// Maybe there is no parent tag?
									switch (Elem->TagId)
									{
										case TAG_TD:
										case TAG_TH:
										{
											// Find a TBODY or TABLE to attach a new ROW
											LHtmlElement *Attach = Elem->Parent;
											while (Attach)
											{
												if (Attach->IsTable() || Attach->TagId == TAG_TBODY)
													break;
												Attach = Attach->Parent;
											}
											if (Attach)
											{
												// Create a new ROW
												LHtmlElement *NewRow = CreateElement(Attach);
												if (NewRow)
												{
													NewRow->Tag.Reset(NewStr("tr"));
													NewRow->TagId = TAG_TR;
													NewRow->Info = GetTagInfo(NewRow->Tag);
													
													bool IsAttach = Attach->Children.HasItem(NewRow);
													if (IsAttach)
													{
														OpenTags.Add(NewRow);
														NewRow->Attach(Elem);
														// LgiTrace("Inserted new TAG_TR: %p\n", NewRow);
													}
												}
												else OnParseError(_FL, "Couldn't allocate implicit <tr>.");
											}
											// else LAssert(!"What now?");											
											break;
										}
										default:
										{
											// LgiTrace("%s:%i - Warning: '%s' is missing it's parent.\n", _FL, Elem->Tag.Get());
											break;
										}
									}
								}
							}
						}
					}
					#endif

					OpenTags.Add(Elem);
					
					if (Elem->TagId == TAG_IFRAME)
					{
						bool Loaded = false;
						LVariant Src;
						if (Elem->GetValue("src", Src) && View && View->GetEnv())
						{
							auto j = View->GetEnv()->NewJob();
							if (j)
							{
								j->Uri.Reset(Src.ReleaseStr());
								j->Env = View->GetEnv();
								j->UserData = Elem;
								j->UserUid = View ? View->GetDocumentUid() : 0;

								// LgiTrace("%s:%i - new job %p, %p\n", _FL, j, j->UserData);

								auto Result = View->GetEnv()->GetContent(j);
								if (Result == LDocumentEnv::LoadImmediate)
								{
									if (auto stream = j->GetStream())
									{
										uint64 len = stream->GetSize();
										if (len > 0)
										{
											LAutoString a(new char[len + 1]);
											ssize_t r = stream->Read(a, len);
											a[r] = 0;
											
											if (auto child = CreateElement(Elem))
											{
												bool BackOut = false;
												LArray<LHtmlElement*> ot;
												ot.Swap(OpenTags); // save the open tags, to restore afterwards.
												

												ParseHtml(child, a, Depth + 1, false, &BackOut);

												OpenTags.Swap(ot);
												Loaded = true;
												IFrameFallbackStart = Elem->Children.Length();
											}
										}
									}
								}
							}
						}

						printf("%s:%i - loaded=%i\n", _FL, Loaded);
					}
				}
				else
				{
					// Child tag
					DoChildTag:
					if (auto c = CreateElement(Elem))
					{
						bool BackOut = false;

						s = ParseHtml(c, s, Depth + 1, InPreTag, &BackOut);
						if (BackOut)
						{
							c->Detach();
							DeleteObj(c);
							return s;
						}
						else if (IsBlock(c->Display()))
						{
							while (c->Children.Length())
							{
								LHtmlElement *Last = c->Children.Last();

								if (Last->TagId == CONTENT &&
									!ValidStrW(Last->Txt) &&
									Last->Children.Length() == 0)
								{
									Last->Detach();
									DeleteObj(Last);
								}
								else break;
							}
						}
					}
				}
			}
			else if (s[1] == '/')
			{
				// End tag
				char *PreTag = s;
				s += 2;
				while (*s == '/')
					s++;

				// This code segment detects out of order HTML tags
				// and skips them. If we didn't do this then the parser
				// would get stuck on a Tag which has already been closed
				// and would return to the very top of the recursion.
				//
				// e.g.
				//		<font>
				//			<b>
				//			</font>
				//		</b>
				auto EndBracket = strchr(s, '>');
				if (EndBracket)
				{
					auto e = EndBracket;
					while (e > s && strchr(LWhiteSpace, e[-1]))
						e--;
					LString Name(s, e - s);
					LHtmlElement *Open = GetOpenTag(Name);					
					if (Open)
					{
						Open->WasClosed = true;
					}
					else
					{
						s = EndBracket + 1;
						continue;
					}
				}
				else
				{
					s += strlen(s);
					continue;
				}

				if (Elem->Tag)
				{
					// Compare against our tag
					char *t = Elem->Tag;
					while (*s && *t && toupper(*s) == toupper(*t))
					{
						s++;
						t++;
					}

					SkipWhiteSpace(s);

					if (*s == '>')
					{
						LHtmlElement *t;
						while ((t = OpenTags.Last()))
						{
							CloseTag(t);
							if (t == Elem ||
								OpenTags.Length() == 0)
							{
								break;
							}
						}
						s++;

						if (Elem->TagId == TAG_IFRAME && IFrameFallbackStart >= 0)
						{
							// After the <iframe> tag is closed, remove the 
							// child which contains the "no iframe" inline content
							while (Elem->Children.Length() > static_cast<size_t>(IFrameFallbackStart))
							{
								LHtmlElement *Last = Elem->Children.Last();
								Last->Detach();
								DeleteObj(Last);
							}
							IFrameFallbackStart = -1;
						}

						if (IsBlock(Elem->Display()) || Elem->TagId == TAG_BR)
						{
							SkipNonDisplay(s);
						}

						if (Elem->Parent)
						{
							return s;
						}
					}
				}
				else
				{
					// Error case happens with borked HTML
					s = EndBracket + 1;
				}

				if (Elem->Parent)
				{
					return PreTag;
				}
			}
			else
			{
				goto PlainText;
			}
		}
		else if (*s)
		{
			// Text child
			PlainText:
			char *n = NextTag(s);
			ssize_t Len = n ? n - s : strlen(s);
			
			LAutoWString WStr(CleanText(s, Len, true, InPreTag));
			if (WStr && *WStr)
			{
				// This loop processes the text into lengths that need different treatment
				enum TxtClass
				{
					TxtNone,
					TxtEmoji,
					TxtEol,
					TxtNull,
				};

				char16 *Start = WStr;
				LHtmlElement *Child = NULL;
				for (char16 *c = WStr; true; c++)
				{
					TxtClass Cls = TxtNone;
					
					/*
					if (Html->d->DecodeEmoji && *c >= EMOJI_START && *c <= EMOJI_END)
						Cls = TxtEmoji;
					else
					*/
					if (InPreTag && *c == '\n')
						Cls = TxtEol;
					else if (!*c)
						Cls = TxtNull;

					if (Cls)
					{
						if (c > Start)
						{
							// Emit the text before the point of interest...
							LAutoWString Cur;
							if (Start == WStr && !*c)
							{
								// Whole string
								Cur = WStr;
							}
							else
							{
								// Sub-string
								Cur.Reset(NewStrW(Start, c - Start));
							}

							if (Elem->Children.Length() == 0 &&
								(!Elem->Info || !Elem->Info->NoText()) &&
								!Elem->Txt &&
								Elem->TagId != TAG_IFRAME)
							{
								Elem->Txt = Cur;
							}
							else if ((Child = CreateElement(Elem)))
							{
								Child->Txt = Cur;
							}
						}

						// Now process the text of interest...
						if (Cls == TxtEol)
						{
							// Emit the <br> tag
							LHtmlElement *br = CreateElement(Elem);
							if (br)
							{
								br->Tag.Reset(NewStr("br"));
								if ((br->Info = GetTagInfo(br->Tag)))
									br->TagId = br->Info->Id;
							}
							Start = c + 1;
						}
					}
					
					// Check for the end of string...
					if (!*c)
						break;
				}

			}

			s = n;
		}

		IsFirst = false;
	}

	#if CRASH_TRACE
	LgiTrace("::ParseHtml end\n");
	#endif

	return nullptr;
}

char16 *LHtmlParser::CleanText(const char *s, ssize_t Len, bool ConversionAllowed, bool KeepWhiteSpace)
{
	static const char *DefaultCs = "iso-8859-1";
	char16 *t = 0;

	if (s && Len > 0)
	{
		bool Has8 = false;
		if (Len >= 0)
		{
			for (int n = 0; n < Len; n++)
			{
				if (s[n] & 0x80)
				{
					Has8 = true;
					break;
				}
			}
		}
		else
		{
			for (int n = 0; s[n]; n++)
			{
				if (s[n] & 0x80)
				{
					Has8 = true;
					break;
				}
			}
		}
		
		bool DocAndCsTheSame = false;
		if (DocCharSet && View && View->GetCharset())
		{
			DocAndCsTheSame = _stricmp(DocCharSet, View->GetCharset()) == 0;
		}

		if (!DocAndCsTheSame &&
			DocCharSet &&
			View &&
			View->GetCharset() &&
			!View->GetOverideDocCharset())
		{
			const char *ViewCs = View->GetCharset();
			char *DocText = (char*)LNewConvertCp(DocCharSet, s, ViewCs, Len);
			if (DocText)
			{
				t = (char16*) LNewConvertCp(LGI_WideCharset, DocText, DocCharSet, -1);
				DeleteArray(DocText);
			}
			else
			{
				// Can't convert to doc charset? iconv missing?
				t = Utf8ToWide(s, Len);
			}
		}
		else if (DocCharSet)
		{
			t = (char16*) LNewConvertCp(LGI_WideCharset, s, DocCharSet, Len);
		}
		else
		{
			const char *ViewCs = View ? View->GetCharset() : NULL;
			t = (char16*) LNewConvertCp(LGI_WideCharset, s, ViewCs?ViewCs:DefaultCs, Len);
		}

		if (t && ConversionAllowed)
		{
			char16 *o = t;
			for (char16 *i=t; *i; )
			{
				switch (*i)
				{
					case '&':
					{
						i++;
						
						if (*i == '#')
						{
							// Unicode Number
							char n[32] = "", *p = n;
							
							i++;
							
							uint32_t Ch = 0;
							if (*i == 'x' || *i == 'X')
							{
								// Hex number
								i++;
								while (	*i &&
										(
											IsDigit(*i) ||
											(*i >= 'A' && *i <= 'F') ||
											(*i >= 'a' && *i <= 'f')
										) &&
										(p - n) < 31)
								{
									*p++ = (char)*i++;
								}
								*p = 0;
								Ch = static_cast<uint32_t>(Atoi(n, 16));
							}
							else
							{
								// Decimal number
								while (*i && IsDigit(*i) && (p - n) < 31)
								{
									*p++ = (char)*i++;
								}
								*p = 0;
								Ch = static_cast<uint32_t>(Atoi(n));
							}
							
							if (Ch)
							{
								if (sizeof(*o) < 4)
								{
									ssize_t Len = 4;
									LgiUtf32To16(Ch, (uint16_t*&)o, Len);
								}
								else
								{
									*o++ = Ch;
								}
							}
							
							if (*i && *i != ';')
								i--;
						}
						else
						{
							// Named Char
							char16 *e = i;
							while (*e && IsAlpha(*e) && *e != ';')
							{
								e++;
							}
							
							LAutoWString Var(NewStrW(i, e-i));							
							char16 Char = LHtmlStatic::Inst->VarMap.Find(Var);
							if (Char)
							{
								*o++ = Char;
								i = e;
							}
							else
							{
								i--;
								*o++ = *i;
							}
						}
						break;
					}
					case '\r':
					{
						break;
					}
					case ' ':
					case '\t':
					case '\n':
					{
						if (KeepWhiteSpace)
						{
							*o++ = *i;
						}
						else
						{
							*o++ = ' ';

							// Skip furthur whitespace
							while (i[1] && IsWhite(i[1]))
							{
								i++;
							}
						}
						break;
					}
					default:
					{
						// Normal char
						*o++ = *i;
						break;
					}
				}

				if (*i) i++;
				else break;
			}
			*o++ = 0;
		}
	}

	if (t && !*t)
	{
		DeleteArray(t);
	}

	return t;
}

void LHtmlParser::_TraceOpenTags()
{
	LStringPipe p;
	for (unsigned i = 0; i < OpenTags.Length(); i++)
	{
		LHtmlElement *t = OpenTags[i];
		p.Print(", %s", t->Tag.Get());
		
		LVariant Id;
		if (t->GetValue("id", Id))
		{
			p.Print("#%s", Id.Str());
		}
	}
	char *s = p.NewStr();
	if (s)
	{
		LgiTrace("Open tags = '%s'\n", s + 2);
		DeleteArray(s);
	}
}

bool LHtmlParser::ParseColour(const char *s, LCss::ColorDef &c)
{
	if (s)
	{
		int m;

		if (*s == '#')
		{
			s++;

			ParseHexColour:
			int i = htoi(s);
			size_t l = strlen(s);
			if (l == 3)
			{
				int r = i >> 8;
				int g = (i >> 4) & 0xf;
				int b = i & 0xf;

				c.Type = LCss::ColorRgb;
				c.Rgb32 = Rgb32(r | (r<<4), g | (g << 4), b | (b << 4));
			}
			else if (l == 4)
			{
				int r = (i >> 12) & 0xf;
				int g = (i >> 8) & 0xf;
				int b = (i >> 4) & 0xf;
				int a = i & 0xf;
				c.Type = LCss::ColorRgb;
				c.Rgb32 = Rgba32(	r | (r <<4 ),
									g | (g << 4),
									b | (b << 4),
									a | (a << 4));
			}
			else if (l == 6)
			{
				c.Type = LCss::ColorRgb;
				c.Rgb32 = Rgb32(i >> 16, (i >> 8) & 0xff, i & 0xff);
			}
			else if (l == 8)
			{
				c.Type = LCss::ColorRgb;
				c.Rgb32 = Rgba32(i >> 24, (i >> 16) & 0xff, (i >> 8) & 0xff, i & 0xff);
			}
			else
			{
				return false;
			}
			
			return true;
		}
		else if ((m = LHtmlStatic::Inst->ColourMap.Find(s)) >= 0)
		{
			c.Type = LCss::ColorRgb;
			c.Rgb32 = Rgb24To32(m);
			return true;
		}
		else if (!_strnicmp(s, "rgb", 3))
		{
			s += 3;
			SkipWhiteSpace(s);
			if (*s == '(')
			{
				s++;
				LArray<uint8_t> Col;
				while (Col.Length() < 3)
				{
					SkipWhiteSpace(s);
					if (IsDigit(*s))
					{
						Col.Add(atoi(s));
						while (*s && IsDigit(*s)) s++;
						SkipWhiteSpace(s);
						if (*s == ',') s++;
					}
					else break;
				}

				SkipWhiteSpace(s);
				if (*s == ')' && Col.Length() == 3)
				{
					c.Type = LCss::ColorRgb;
					c.Rgb32 = Rgb32(Col[0], Col[1], Col[2]);
					return true;
				}
			}
		}
		else if (IsDigit(*s) || (tolower(*s) >= 'a' && tolower(*s) <= 'f'))
		{
			goto ParseHexColour;
		}
	}

	return false;
}

bool LHtmlParser::Is8Bit(const char *s)
{
	while (*s)
	{
		if (((uchar)*s) & 0x80)
			return true;
		s++;
	}
	return false;
}
