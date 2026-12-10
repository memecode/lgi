/*
	This file is included in both the LVirtualMachinePriv::Execute and LVirtualMachinePriv::Decompile
	That way the "parsing" of instructions is the same.
	
	During decompile the define VM_DECOMP is active.
	
	During execution the define VM_EXECUTE is active.

*/

#undef OperandError
#undef JumpError

#ifdef VM_EXECUTE
	#define OperandError(n) OnException(_FL, CurrentScriptAddress - 1, "Operand read past end of bytecode")
#else
	#define OperandError(n) if (Log) Log->Print("%p Truncated instruction: %i byte operand past end of bytecode\n", CurrentScriptAddress - 1, (int)(n));
#endif

// Operand bounds guard. The instruction opcode has already been read, so c.u8
// points at an operand of n bytes. 'Complete' is the per-instruction flag that lets
// a truncated operand exit the whole instruction, not just an argument loop.
#define CheckOperand(n)		if (c.u8 + (n) > e) { OperandError(n); SetScriptError; Complete = false; break; }

#ifdef VM_EXECUTE
	#define JumpError() OnException(_FL, CurrentScriptAddress - 1, "Jump target outside bytecode")
#else
	#define JumpError() if (Log) Log->Print("%p Jump target outside bytecode\n", CurrentScriptAddress - 1);
#endif
#define CheckJump(Delta)		if ((ssize_t)(c.u8 - Base) + (Delta) < 0 || (ssize_t)(c.u8 - Base) + (Delta) > (ssize_t)(e - Base)) { JumpError(); SetScriptError; Complete = false; break; }

#ifdef VM_EXECUTE
#define Resolve()			ResolveOperand(CurrentScriptAddress - 1, Complete)
#define LResolveRef(nm)		LVariant *nm =
#else
#define Resolve()			CheckOperand(sizeof(LVarRef)); c.u8 += sizeof(LVarRef)
#define LResolveRef(nm)		
// LVarRef *
#endif

#undef LScriptRef
#define LScriptRef(n) SafeRef(c.u8 + (n) * sizeof(LVarRef))

default:
{
	bool Complete = true;
	#if 1// VM_DECOMP
	if (Log)
		Log->Print("\t%p Unknown instruction %i (%s)\n",
					CurrentScriptAddress - 1,
					c.u8[-1], InstToString((LInstruction)c.u8[-1]));
	#endif
	OnException(_FL, CurrentScriptAddress, "Unknown instruction");
	SetScriptError;
	if (!Complete) break;
	break;
}
case INop:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Nop\n", CurrentScriptAddress - 1);
	#endif
	if (!Complete) break;
	break;
}
case ICast:
{
	bool Complete = true;
	CheckOperand(sizeof(LVarRef) + 1);
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Cast %s",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr());
	#endif
	LResolveRef(Var) Resolve();
	if (!Complete) break;
	uint8_t Type = *c.u8++;
	#if VM_DECOMP
	if (Log)
		Log->Print(" to %s\n", LVariant::TypeToString((LVariantType)Type));
	#endif
	#if VM_EXECUTE
	switch (Type)
	{
		case GV_INT32:
		{
			*Var = Var->CastInt32();
			break;
		}
		case GV_STRING:
		{
			*Var = Var->CastString();
			break;
		}
		case GV_DOM:
		{
			*Var = Var->CastDom();
			break;
		}
		case GV_DOUBLE:
		{
			*Var = Var->CastDouble();
			break;
		}
		case GV_INT64:
		{
			*Var = Var->CastInt32();
			break;
		}
		case GV_BOOL:
		{
			*Var = Var->CastBool();
			break;
		}
		default:
		{
			LString s;
			s.Printf("%s ICast warning: unknown type %i/%s\n",
							Code->AddrToSourceRef(CurrentScriptAddress),
							Var->Type,
							LVariant::TypeToString(Var->Type));
			if (Log)
				Log->Write(s, s.Length());
			if (LVirtualMachine::BreakOnWarning)
				OnException(NULL, -1, CurrentScriptAddress, s);
			Status = ScriptWarning;
			break;
		}
	}
	#endif
	if (!Complete) break;
	break;
}
case IAssign:
{
	bool Complete = true;
	CheckOperand(2 * sizeof(LVarRef));
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Assign %s <- %s\n",
				CurrentScriptAddress - 1,
				LScriptRef(0).GetStr(),
				LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	*Dst = *Src;
	#endif
	if (!Complete) break;
	break;
}
case IJump:
{
	bool Complete = true;
	CheckOperand(sizeof(int32));
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Jump by %i (to 0x%x)\n",
			CurrentScriptAddress - 1,
			LScriptRead<int32>(c.u8 + (0) * sizeof(int32)),
			CurrentScriptAddress + 4 + LScriptRead<int32>(c.u8 + (0) * sizeof(int32)));
	#endif
	#ifdef VM_EXECUTE
	int32 Jmp = LScriptRead<int32>(c.u8);
	#endif
	c.u8 += sizeof(int32);
	#ifdef VM_EXECUTE
	CheckParam(Jmp != 0);
	CheckJump(Jmp);
	c.u8 += Jmp;
	#endif
	if (!Complete) break;
	break;
}
case IJumpZero:
{
	bool Complete = true;
	CheckOperand(sizeof(LVarRef) + sizeof(int32));
	#if VM_DECOMP
	if (Log)
		Log->Print("%p JumpZ(%s) by 0x%x\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRead<int32>(c.u8 + (1) * sizeof(int32)));
	#endif
	LResolveRef(Exp) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	int32 Jmp = LScriptRead<int32>(c.u8);
	#endif
	c.u8 += sizeof(int32);
	#ifdef VM_EXECUTE
	if (!Exp->CastInt32())
	{
		CheckJump(Jmp);
		c.u8 += Jmp;
	}
	#endif
	if (!Complete) break;
	break;
}
case IUnaryPlus:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p UnaryPlus %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr());
	#endif

	LResolveRef(Var) Resolve();
	if (!Complete) break;
	if (!Complete) break;

	#ifdef VM_EXECUTE
	switch (Var->Type)
	{
		case GV_DOUBLE:
			*Var = +Var->CastDouble();
			break;
		case GV_INT64:
			*Var = +Var->CastInt64();
			break;
		case GV_INT32:
			*Var = +Var->CastInt32();
			break;
		case GV_BOOL:
			*Var = +Var->CastBool();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IUnaryMinus:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p UnaryMinus %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr());
	#endif
	
	LResolveRef(Var) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	switch (Var->Type)
	{
		case GV_DOUBLE:
			*Var = -Var->CastDouble();
			break;
		case GV_INT64:
			*Var = -Var->CastInt64();
			break;
		default:
			*Var = -Var->CastInt32();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IBitwiseOr:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p BitwiseOr %s | %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = Dst->CastInt64() | Src->CastInt64();
	#endif
	if (!Complete) break;
	break;
}
case IBitwiseAnd:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p BitwiseAnd %s & %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = Dst->CastInt64() & Src->CastInt64();
	#endif
	if (!Complete) break;
	break;
}
case IBitwiseXor:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p BitwiseXor %s & %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = Dst->CastInt64() ^ Src->CastInt64();
	#endif
	if (!Complete) break;
	break;
}
case IBitwiseNegate:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p BitwiseNegate %s = ~%s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(0).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	*Dst = ~Dst->CastInt64();
	#endif
	if (!Complete) break;
	break;
}
case IShiftLeft:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p ShiftLeft %s << %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = Dst->CastInt64() << Src->CastInt64();
	#endif
	if (!Complete) break;
	break;
}
case IShiftRight:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Plus %s += %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = Dst->CastInt64() >> Src->CastInt64();
	#endif
	if (!Complete) break;
	break;
}
case IPlus:
case IPlusEquals:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Plus %s += %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif
	
	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	if (Dst->Str())
	{
		size_t dlen = strlen(Dst->Str());
		char *ss;
		LVariant SrcTmp;
		
		switch (Src->Type)
		{
			case GV_NULL:
				ss = (char*)"(null)";
				break;
			case GV_STRING:
				ss = Src->Str();
				break;
			default:
				SrcTmp = *Src;
				ss = SrcTmp.CastString();
				break;
		}

		if (ss)
		{
			size_t slen = strlen(ss);
			char *s = new char[slen + dlen + 1];
			if (s)
			{
				memcpy(s, Dst->Value.String, dlen);
				memcpy(s + dlen, ss, slen);
				s[dlen + slen] = 0;
				DeleteArray(Dst->Value.String);
				Dst->Value.String = s;
			}
		}
	}
	else switch (DecidePrecision(Dst->Type, Src->Type))
	{
		case GV_DOUBLE:
			*Dst = Dst->CastDouble() + Src->CastDouble();
			break;
		case GV_INT64:
			*Dst = Dst->CastInt64() + Src->CastInt64();
			break;
		default:
			*Dst = Dst->CastInt32() + Src->CastInt32();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IMinus:
case IMinusEquals:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Minus %s -= %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	switch (DecidePrecision(Dst->Type, Src->Type))
	{
		case GV_DOUBLE:
			*Dst = Dst->CastDouble() - Src->CastDouble();
			break;
		case GV_INT64:
			*Dst = Dst->CastInt64() - Src->CastInt64();
			break;
		default:
			*Dst = Dst->CastInt32() - Src->CastInt32();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IMul:
case IMulEquals:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Mul %s *= %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	switch (DecidePrecision(Dst->Type, Src->Type))
	{
		case GV_DOUBLE:
			*Dst = Dst->CastDouble() * Src->CastDouble();
			break;
		case GV_INT64:
			*Dst = Dst->CastInt64() * Src->CastInt64();
			break;
		default:
			*Dst = Dst->CastInt32() * Src->CastInt32();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IDiv:
case IDivEquals:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Div %s /= %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	switch (DecidePrecision(Dst->Type, Src->Type))
	{
		case GV_DOUBLE:
			*Dst = Dst->CastDouble() / Src->CastDouble();
			break;
		case GV_INT64:
			*Dst = Dst->CastInt64() / Src->CastInt64();
			break;
		default:
			*Dst = Dst->CastInt32() / Src->CastInt32();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IMod:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Mod %s %%= %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr(),
			LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	switch (DecidePrecision(Dst->Type, Src->Type))
	{
		case GV_DOUBLE:
			*Dst = fmod(Dst->CastDouble(), Src->CastDouble());
			break;
		case GV_INT64:
			*Dst = Dst->CastInt64() % Src->CastInt64();
			break;
		default:
			*Dst = Dst->CastInt32() % Src->CastInt32();
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IPostInc:
case IPreInc:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p PostInc %s\n",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr());
	#endif

	LResolveRef(v) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	switch (v->Type)
	{
		case GV_DOUBLE:
			*v = v->Value.Dbl + 1;
			break;
		case GV_INT64:
			*v = v->Value.Int64 + 1;
			break;
		default:
			*v = v->CastInt32() + 1;
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IPostDec:
case IPreDec:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p PostDec %sn",
			CurrentScriptAddress - 1,
			LScriptRef(0).GetStr());
	#endif

	LResolveRef(v) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	switch (v->Type)
	{
		case GV_DOUBLE:
			*v = v->Value.Dbl - 1;
			break;
		case GV_INT64:
			*v = v->Value.Int64 - 1;
			break;
		default:
			*v = v->CastInt32() - 1;
			break;
	}
	#endif
	if (!Complete) break;
	break;
}
case IEquals:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s == %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = CompareVariants(Dst, Src) == 0;
	#endif
	if (!Complete) break;
	break;
}
case INotEquals:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print(	"%p %s != %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	*Dst = CompareVariants(Dst, Src) != 0;
	#endif
	if (!Complete) break;
	break;
}
case ILessThan:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s < %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	*Dst = CompareVariants(Dst, Src) < 0;
	#endif
	if (!Complete) break;
	break;
}
case ILessThanEqual:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print(	"%p %s < %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	*Dst = CompareVariants(Dst, Src) <= 0;
	#endif
	if (!Complete) break;
	break;
}
case IGreaterThan:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s < %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	*Dst = CompareVariants(Dst, Src) > 0;
	#endif
	if (!Complete) break;
	break;
}
case IGreaterThanEqual:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s < %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE
	*Dst = CompareVariants(Dst, Src) >= 0;
	#endif
	if (!Complete) break;
	break;
}
case ICallMethod:
{
	bool Complete = true;
	CheckOperand(sizeof(LFunc*) + sizeof(LVarRef) + sizeof(uint16));
	auto Meth = LScriptRead<LFunc*>(c.u8);
	c.u8 += sizeof(Meth);
	if (!Meth)
	{
		Log->Print(	"%s ICallMethod error: No method struct.\n",
					Code->AddrToSourceRef(CurrentScriptAddress - sizeof(Meth)));
		SetScriptError;
		break;
	}

	#ifdef VM_DECOMP
	if (Log)
	{
		Log->Print("%p Call: %s = %s(",
				CurrentScriptAddress - sizeof(Meth) - 1,
				LScriptRef(0).GetStr(),
				Meth->Method.Get());
	}
	#endif
	
	LResolveRef(Ret) Resolve();
	if (!Complete) break;
	int Args = LScriptRead<uint16>(c.u8);
	c.u8 += sizeof(uint16);

	#ifdef VM_EXECUTE			
	LScriptArguments Arg(Vm, Ret, NULL, CurrentScriptAddress);
	#endif
	
	CheckOperand(Args * sizeof(LVarRef));
	for (int i=0; i<Args; i++)
	{
		#if VM_DECOMP
		if (Log)
			Log->Print("%s%s", i?", ":"", LScriptRef(0).GetStr());
		#endif

		#if VM_EXECUTE
		Arg[i] = Resolve();
		#else
		c.u8 += sizeof(LVarRef);
		#endif
	}
	if (!Complete) break;

	#if VM_DECOMP
	if (Log)
		Log->Print(")\n");
	#endif
	
	#if VM_EXECUTE
		auto Hf = dynamic_cast<LHostFunc*>(Meth);
		if (Hf)
		{
			if (!(Hf->Context->*(Hf->Func))(Arg))
			{
				if (Log)
					Log->Print(	"%s ICallMethod error: Method '%s' failed.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								Meth->Method.Get());
				SetScriptError;
			}		
		}
		else
		{
			// Fixme
			if (!Meth->Call(NULL, Arg))
			{
				if (Log)
					Log->Print(	"%s ICallMethod error: Method '%s' failed.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								Meth->Method.Get());
				SetScriptError;
			}
		}

		ON_EXCEPTION(Arg);
	#endif
	if (!Complete) break;
	break;
}
case ICallScript:
{
	bool Complete = true;
	CheckOperand(sizeof(int32) + sizeof(uint16));
	int32 FuncAddr = LScriptRead<int32>(c.u8);
	c.u8 += sizeof(FuncAddr);
	if (FuncAddr < 0 || (uint32_t)FuncAddr >= Code->ByteCode.Length())
	{
		if (Log)
			Log->Print(	"%s ICallScript error: Script function call invalid addr '%p'.\n",
						Code->AddrToSourceRef(CurrentScriptAddress - sizeof(FuncAddr)),
						FuncAddr);
		SetScriptError;
		break;
	}

	uint16 Frame = LScriptRead<uint16>(c.u8);
	c.u8 += sizeof(Frame);

	CheckOperand(sizeof(LVarRef) + sizeof(uint16));
	#if VM_DECOMP
	if (Log)
		Log->Print("%p CallScript: %s = %p(frame=%i)(",
			CurrentScriptAddress - 5,
			LScriptRef(0).GetStr(),
			FuncAddr,
			Frame);
	#endif

	#ifdef VM_EXECUTE

	// Set up stack for function call
	int CurFrameSize = Frames.Last().CurrentFrameSize;
	StackFrame &Sf = Frames.New();
	Sf.CurrentFrameSize = Frame;
	Sf.PrevFrameStart = Locals.Length() ? Scope[1] - &Locals[0] : 0;
	Sf.ReturnValue = LScriptRead<LVarRef>(c.u8);
	c.u8 += sizeof(Sf.ReturnValue);
	if (Sf.ReturnValue.Scope == SCOPE_LOCAL)
		Sf.ReturnValue.Index -= CurFrameSize;
	uint16 Args = LScriptRead<uint16>(c.u8);
	c.u8 += sizeof(Args);

	// Increase the local stack size
	size_t LocalsBase = Locals.Length();
	size_t LocalsPos = Scope[SCOPE_LOCAL] - Locals.AddressOf();
	Locals.SetFixedLength(false);
	Locals.Length(LocalsBase + Frame);
	Locals.SetFixedLength();
	Scope[SCOPE_LOCAL] = Locals.AddressOf(LocalsPos);
	
	// Put the arguments of the function call into the local array
	LArray<LVariant*> Arg;
	
	#else
	
	LResolveRef(Ret) Resolve();
	if (!Complete) break;
	int Args = LScriptRead<uint16>(c.u8);
	c.u8 += sizeof(uint16);
	
	#endif
	
	CheckOperand(Args * sizeof(LVarRef));
	for (int i=0; i<Args; i++)
	{
		#if VM_DECOMP
		if (Log)
			Log->Print("%s%s", i?",":"", LScriptRef(0).GetStr());
		#endif

		#if VM_EXECUTE
		Locals[LocalsBase+i] = *Resolve();
		#else
		c.u8 += sizeof(LVarRef);
		#endif
	}
	if (!Complete) break;

	#if VM_EXECUTE
	// Set IP to start of function
	Sf.ReturnIp = CurrentScriptAddress;
	c.u8 = Base + FuncAddr;
	Scope[SCOPE_LOCAL] = Locals.AddressOf(LocalsBase); // This can evaluation to NULL when there is NO locals.
	#endif

	#if VM_DECOMP
	if (Log)
		Log->Print(")\n");
	#endif
	if (!Complete) break;
	break;
}
case IRet:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Ret %s\n", CurrentScriptAddress - 1, LScriptRef(0).GetStr());
	#endif

	LResolveRef(ReturnValue) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	if (Frames.Length() > 0)
	{
		StackFrame Sf = Frames[Frames.Length()-1];
		LVarRef &Ret = Sf.ReturnValue;
		LVariant *RetVar = &Scope[Ret.Scope][Ret.Index];
		// LgiTrace("IRet to %i:%i\n", Ret.Scope, Ret.Index);
		if (Ret.Scope == SCOPE_LOCAL)
			LAssert(Locals.PtrCheck(RetVar));
		if (Ret.Scope != SCOPE_REGISTER)
			CheckParam(RetVar->Type == GV_NULL ||
				ReturnValue->Type == GV_NULL ||
				RetVar->Type == ReturnValue->Type);
		*RetVar = *ReturnValue;

		Frames.Length(Frames.Length()-1);
		
		Locals.SetFixedLength(false);
		if (Locals.Length() >= Sf.CurrentFrameSize)
		{
			ssize_t Base = Locals.Length() - Sf.CurrentFrameSize;
			/*
			if (ArgsOutput)
			{
				if (Frames.Length() == 0)
				{
					for (unsigned i=0; i<ArgsOutput->Length(); i++)
					{
						*(*ArgsOutput)[i] = Locals[Base+i];
					}
				}
			}
			*/

			// LgiTrace("%s:%i Locals %i -> %i\n", _FL, Locals.Length(), Base);
			Locals.Length(Base);
			Scope[SCOPE_LOCAL] = &Locals[Sf.PrevFrameStart];
		}
		else
		{
			// LgiTrace("%s:%i - Locals %i -> %i\n", _FL, Locals.Length(), 0);
			Locals.Length(0);
			Scope[SCOPE_LOCAL] = NULL;
		}
		Locals.SetFixedLength();

		c.u8 = Base + Sf.ReturnIp;
	}
	else
	{
		ExitScriptExecution;
	}
	#endif
	if (!Complete) break;
	break;
}
case IArrayGet:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print(	"%p ArrayGet %s = %s[%s]\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr(),
					LScriptRef(2).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Var) Resolve();
	if (!Complete) break;
	LResolveRef(Idx) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE
	switch (Var->Type)
	{
		case GV_LIST:
		{
			CheckParam(Var->Value.Lst);
			LVariant *t = Var->Value.Lst->ItemAt(Idx->CastInt32());
			if (t)
			{
				if (Var == Dst)
				{
					if (Var->Value.Lst->Delete(t))
					{
						*Var = *t;
						// List copies share storage, so detach t before DeleteObj releases it.
						if (t->Type == GV_LIST)
							t->Type = GV_NULL;
						DeleteObj(t);
					}
					else CheckParam(!"List delete failed.");
				}
				else *Dst = *t;
			}
			else Dst->Empty();
			break;
		}
		case GV_HASHTABLE:
		{
			CheckParam(Var->Value.Hash);
			LVariant *t = (LVariant*)Var->Value.Hash->Find(Idx->CastString());
			if (t) *Dst = *t;
			else Dst->Empty();
			break;
		}
		case GV_CUSTOM:
		{
			LCustomType *T = Var->Value.Custom.Dom;
			size_t Sz = T->Sizeof();
			int Index = Idx->CastInt32();

			Dst->Type = GV_CUSTOM;
			Dst->Value.Custom.Dom = T;
			Dst->Value.Custom.Data = Var->Value.Custom.Data + (Sz * Index);
			break;
		}
		case GV_STRING:
		{
			auto c = Var->Str();
			auto i = Idx->CastInt64();
			if (!c || i < 0)
				break;

			LUtf8Ptr p(c);
			uint32_t ch;
			do
			{
				ch = p;
				if (i-- == 0)
				{
					*Dst = ch;
					break;
				}
				p++;
			}
			while (ch);
			break;
		}
		default:
		{
			LString s;
			s.Printf("%s IArrayGet warning: Can't array deref variant type %i\n",
					Code->AddrToSourceRef(CurrentScriptAddress),
					Var->Type);
			if (Log)
				Log->Write(s, s.Length());
			if (LVirtualMachine::BreakOnWarning)
				OnException(NULL, -1, CurrentScriptAddress, s);
			Status = ScriptWarning;
			break;
		}
	}
	#endif
	if (!Complete) break;
	break;
}
case IArraySet:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print(	"%p ArraySet %s[%s] = %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr(),
					LScriptRef(2).GetStr());
	#endif

	LResolveRef(Var) Resolve();
	if (!Complete) break;
	LResolveRef(Idx) Resolve();
	if (!Complete) break;
	LResolveRef(Val) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	switch (Var->Type)
	{
		case GV_LIST:
		{
			CheckParam(Var->Value.Lst);
			(*Var->Value.Lst).Insert(new LVariant(*Val), Idx->CastInt32());
			break;
		}
		case GV_HASHTABLE:
		{
			CheckParam(Var->Value.Hash);
			LVariant *Old = (LVariant*)Var->Value.Hash->Find(Idx->CastString());
			DeleteObj(Old);
			Var->Value.Hash->Add(Idx->CastString(), new LVariant(*Val));
			break;
		}
		default:
		{
			LString s;
			s.Printf("%s IArraySet warning: Can't dereference type '%s'\n",
					Code->AddrToSourceRef(CurrentScriptAddress),
					LVariant::TypeToString(Var->Type));
			if (Log)
				Log->Write(s, s.Length());
			if (LVirtualMachine::BreakOnWarning)
				OnException(NULL, -1, CurrentScriptAddress, s);
			Status = ScriptWarning;
			break;
		}
	}
	#endif
	if (!Complete) break;
	break;
}
case IAnd:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s && %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	*Dst = (Dst->CastInt32() != 0) && (Src->CastInt32() != 0);
	#endif
	if (!Complete) break;
	break;
}
case IOr:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s || %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Src) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	*Dst = (Dst->CastInt32() != 0) || (Src->CastInt32() != 0);
	#endif
	if (!Complete) break;
	break;
}
case INot:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s = !%s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(0).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	#ifdef VM_EXECUTE
	*Dst = !Dst->CastBool();
	#endif
	if (!Complete) break;
	break;
}
case IDomGet:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s = %s->DomGet(%s, %s)\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr(),
					LScriptRef(2).GetStr(),
					LScriptRef(3).GetStr());
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Dom) Resolve();
	if (!Complete) break;
	LResolveRef(Name) Resolve();
	if (!Complete) break;
	LResolveRef(Arr) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE

		// Return "NULL" in Dst on error
		if (Dst != Dom)
			Dst->Empty();

		switch (Dom->Type)
		{
			case GV_DOM:
			case GV_STREAM:
			case GV_LSURFACE:
			{
				auto *dom = Dom->CastDom();
				CheckParam(dom != NULL);
				char *sName = Name->Str();
				CheckParam(sName);
				bool Ret = dom->GetVariant(sName, *Dst, CastArrayIndex(Arr));
				if (!Ret)
				{
					Dst->Empty();

					LString s;
					s.Printf("%s IDomGet warning: Unexpected %s member '%s'.\n",
							Code->AddrToSourceRef(CurrentScriptAddress),
							LVariant::TypeToString(Dom->Type),
							sName);
					if (Log)
						Log->Write(s, s.Length());
					if (LVirtualMachine::BreakOnWarning)
						OnException(NULL, -1, CurrentScriptAddress, s);
					Status = ScriptWarning;
				}
				break;
			}
			case GV_DATETIME:
			{
				CheckParam(Dom->Value.Date != NULL);
				char *sName = Name->Str();
				CheckParam(sName);
				bool Ret = Dom->Value.Date->GetVariant(sName, *Dst, CastArrayIndex(Arr));
				if (!Ret)
				{
					Dst->Empty();
					LString s;
					s.Printf("%s IDomGet warning: Unexpected %s member '%s'.\n",
							Code->AddrToSourceRef(CurrentScriptAddress),
							LVariant::TypeToString(Dom->Type),
							sName);
					if (Log)
						Log->Write(s, s.Length());
					if (LVirtualMachine::BreakOnWarning)
						OnException(NULL, -1, CurrentScriptAddress, s);
					Status = ScriptWarning;
				}
				break;
			}
			case GV_CUSTOM:
			{
				LCustomType *Type = Dom->Value.Custom.Dom;
				if (Type)
				{
					int Fld;
					if (Name->Type == GV_INT32)
						Fld = Name->Value.Int;
					else
						Fld = Type->IndexOf(Name->Str());
					
					int Index = Arr ? Arr->CastInt32() : 0;
					Type->Get(Fld, *Dst, Dom->Value.Custom.Data, Index);
				}
				break;
			}
			case GV_LIST:
			{
				CheckParam(Dom->Value.Lst);
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				if (p == ObjLength)
					(*Dst) = (int)Dom->Value.Lst->Length();
				break;
			}
			case GV_HASHTABLE:
			{
				CheckParam(Dom->Value.Hash);
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				if (p == ObjLength)
					(*Dst) = (int)Dom->Value.Hash->Length();
				break;
			}
			case GV_BINARY:
			{
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				if (p == ObjLength)
					(*Dst) = Dom->Value.Binary.Length;
				break;
			}
			case GV_INT32:
			{
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				switch (p)
				{
					case TypeString:
					{
						char s[32];
						sprintf_s(s, sizeof(s), "%i", Dom->Value.Int);
						*Dst = s;
						break;
					}
					case TypeDouble:
					{
						*Dst = (double)Dom->Value.Int;
						break;
					}
					default:
					{
						Dst->Empty();
						LString s;
						s.Printf("%s IDomGet warning: Unexpected int32 member '%s'.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								sName);
						if (Log)
							Log->Write(s, s.Length());
						if (LVirtualMachine::BreakOnWarning)
							OnException(NULL, -1, CurrentScriptAddress, s);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			case GV_INT64:
			{
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				switch (p)
				{
					case TypeString:
					{
						char s[32];
						sprintf_s(s, sizeof(s), LPrintfInt64, Dom->Value.Int64);
						*Dst = s;
						break;
					}
					case TypeDouble:
					{
						*Dst = (double)Dom->Value.Int64;
						break;
					}
					default:
					{
						Dst->Empty();
						LString s;
						s.Printf("%s IDomGet warning: Unexpected int64 member '%s'.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								sName);
						if (Log)
							Log->Write(s, s.Length());
						if (LVirtualMachine::BreakOnWarning)
							OnException(NULL, -1, CurrentScriptAddress, s);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			case GV_DOUBLE:
			{
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				switch (p)
				{
					case TypeString:
					{
						char s[32];
						sprintf_s(s, sizeof(s), "%g", Dom->Value.Dbl);
						*Dst = s;
						break;
					}
					case TypeInt:
					{
						*Dst = (int64)Dom->Value.Dbl;
						break;
					}
					default:
					{
						Dst->Empty();
						LString s;
						s.Printf("%s IDomGet warning: Unexpected double member '%s'.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								sName);
						if (Log)
							Log->Write(s, s.Length());
						if (LVirtualMachine::BreakOnWarning)
							OnException(NULL, -1, CurrentScriptAddress, s);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			case GV_STRING:
			case GV_LSTRING:
			{
				char *sName = Name->Str();
				CheckParam(sName);
				LDomProperty p = LStringToDomProp(sName);
				switch (p)
				{
					case ObjLength:
					{
						(*Dst) = (int)strlen(Dom->Str());
						break;
					}
					case TypeInt:
					{
						(*Dst) = Dom->CastInt32();
						break;
					}
					case TypeDouble:
					{
						(*Dst) = Dom->CastDouble();
						break;
					}
					default:
					{
						Dst->Empty();
						LString s;
						s.Printf("%s IDomGet warning: Unexpected string member '%s'.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								sName);
						if (Log)
							Log->Write(s, s.Length());
						if (LVirtualMachine::BreakOnWarning)
							OnException(NULL, -1, CurrentScriptAddress, s);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			case GV_NULL:
			{
				LString s;
				s.Printf("%s IDomGet warning: Can't deref NULL object.\n",
						Code->AddrToSourceRef(CurrentScriptAddress));
				if (Log)
					Log->Write(s, s.Length());
				if (LVirtualMachine::BreakOnWarning)
					OnException(NULL, -1, CurrentScriptAddress, s);
				Status = ScriptWarning;
				break;
			}
			default:
			{
				LString s;
				s.Printf("%s IDomGet warning: Unexpected type %s (Src=%s:%i IP=0x%x).\n",
						Code->AddrToSourceRef(CurrentScriptAddress),
						LVariant::TypeToString(Dom->Type),
						_FL,
						CurrentScriptAddress);
				if (Log)
					Log->Write(s, s.Length());
				if (LVirtualMachine::BreakOnWarning)
					OnException(NULL, -1, CurrentScriptAddress, s);
				Status = ScriptWarning;
				break;
			}
		}

	#endif
	if (!Complete) break;
	break;
}
case IDomSet:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s->DomSet(%s, %s) = %s\n",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr(),
					LScriptRef(2).GetStr(),
					LScriptRef(3).GetStr());
	#endif

	LResolveRef(Dom) Resolve();
	if (!Complete) break;
	LResolveRef(Name) Resolve();
	if (!Complete) break;
	LResolveRef(Arr) Resolve();
	if (!Complete) break;
	LResolveRef(Value) Resolve();
	if (!Complete) break;
	
	#ifdef VM_EXECUTE

	char *sName = Name->Str();
	if (!sName)
	{
		if (Log)
			Log->Print("%s IDomSet error: No name string.\n",
						Code->AddrToSourceRef(CurrentScriptAddress));
		SetScriptError;
		break;
	}

	switch (Dom->Type)
	{
		case GV_DOM:
		// case GV_GFILE:
		case GV_STREAM:
		case GV_LSURFACE:
		{
			auto *dom = Dom->CastDom();
			CheckParam(dom != NULL);
			bool Ret = dom->SetVariant(sName, *Value, CastArrayIndex(Arr));
			if (!Ret)
			{
				if (Log)
					Log->Print("%s IDomSet warning: Unexpected %s member '%s'.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								LVariant::TypeToString(Dom->Type),
								sName);
				Status = ScriptWarning;
			}
			break;
		}
		case GV_DATETIME:
		{
			CheckParam(Dom->Value.Date != NULL);
			bool Ret = Dom->Value.Date->SetVariant(sName, *Value, CastArrayIndex(Arr));
			if (!Ret)
			{
				if (Log)
					Log->Print("%s IDomSet warning: Unexpected %s member '%s'.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								LVariant::TypeToString(Dom->Type),
								sName);
				Status = ScriptWarning;
			}
			break;
		}
		case GV_CUSTOM:
		{
			LCustomType *Type = Dom->Value.Custom.Dom;
			if (Type)
			{
				int Fld;
				if (IsDigit(*sName))
					Fld = atoi(sName);
				else
					Fld = Type->IndexOf(sName);
				
				int Index = Arr ? Arr->CastInt32() : 0;
				if (!Type->Set(Fld, *Value, Dom->Value.Custom.Data, Index) &&
					Log)
				{
					Log->Print("%s IDomSet warning: Couldn't set '%s' on custom type.\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								sName);
				}
			}
			break;
		}
		case GV_STRING:
		{
			LDomProperty p = LStringToDomProp(sName);
			switch (p)
			{
				case ObjLength:
				{
					char *s;
					int DLen = Value->CastInt32();
					if (DLen && (s = new char[DLen+1]))
					{
						size_t SLen = Dom->Str() ? strlen(Dom->Str()) : 0;
						if (SLen)
							memcpy(s, Dom->Str(), SLen);
						memset(s+SLen, ' ', DLen-SLen);
						s[DLen] = 0;
						DeleteArray(Dom->Value.String);
						Dom->Value.String = s;
					}
					else Dom->Empty();

					break;
				}
				case TypeInt:
				{
					*Dom = Value->CastInt32();
					Dom->Str();
					break;
				}
				case TypeDouble:
				{
					*Dom = Value->CastDouble();
					Dom->Str();
					break;
				}
				default:
				{
					if (Log)
						Log->Print("%s IDomSet warning: Unexpected string member %s.\n",
									Code->AddrToSourceRef(CurrentScriptAddress),
									sName);
					Status = ScriptWarning;
					break;
				}
			}
			break;
		}
		default:
		{
			if (Log)
				Log->Print("%s IDomSet warning: Unexpected type %s.\n",
							Code->AddrToSourceRef(CurrentScriptAddress),
							LVariant::TypeToString(Dom->Type));
			Status = ScriptWarning;
			break;
		}
	}

	#endif
	if (!Complete) break;
	break;
}
case IDomCall:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p %s = %s->DomCall(%s, ",
					CurrentScriptAddress - 1,
					LScriptRef(0).GetStr(),
					LScriptRef(1).GetStr(),
					LScriptRef(2).GetStr());
	#else
	LVarRef DstRef = LScriptRead<LVarRef>(c.u8);
	#endif

	LResolveRef(Dst) Resolve();
	if (!Complete) break;
	LResolveRef(Dom) Resolve();
	if (!Complete) break;
	LResolveRef(Name) Resolve();
	if (!Complete) break;

	#ifdef VM_EXECUTE

		LResolveRef(Args) Resolve();
		int ArgCount = Args->CastInt32();
		char *sName = Name->Str();
		CheckParam(sName)

		if (Dom->Type == GV_CUSTOM)
		{
			#define DEBUG_CUSTOM_METHOD_CALL	1
		
			auto t = Dom->Value.Custom.Dom;
			CheckParam(t);
			auto m = t->GetMethod(sName);
			CheckParam(m);
			CheckParam(m->Params.Length() == ArgCount);
		
			// Set up new stack frame...
			StackFrame &Sf = Frames.New();
			Sf.CurrentFrameSize = m->FrameSize;
			Sf.PrevFrameStart = Locals.Length() ? Scope[1] - &Locals[0] : 0;
			Sf.ReturnValue = DstRef;

			// Increase the local stack size
			AddLocalSize(m->FrameSize + 1);
		
			#if DEBUG_CUSTOM_METHOD_CALL
			LgiTrace("CustomType.Call(%s) Args=%i, Frame=%i, Addr=%i, LocalsBase=%i ",
					sName, ArgCount, m->FrameSize, m->Address, LocalsBase);
			#endif
		
			size_t i = LocalsBase;
			Locals[i++] = *Dom; // this pointer...
			#if DEBUG_CUSTOM_METHOD_CALL
			LString s = Locals[i-1].ToString();
			LgiTrace("This=%s, ", s.Get());
			#endif
			size_t end = i + ArgCount;
			while (i < end)
			{
				Locals[i++] = *Resolve();
				#if DEBUG_CUSTOM_METHOD_CALL
				s = Locals[i-1].ToString();
				LgiTrace("[%i]=%s, ", i-1, s.Get());
				#endif
			}

			// Now adjust the local stack to point to the locals for the function
			Scope[1] = Locals.Length() ? &Locals[LocalsBase] : NULL;

			// Set IP to start of function
			Sf.ReturnIp = CurrentScriptAddress;
			c.u8 = Base + m->Address;

			#if DEBUG_CUSTOM_METHOD_CALL
			LgiTrace("\n");
			#endif
			break;
		}	

		LScriptArguments Arg(Vm, Dst, NULL, CurrentScriptAddress);
		Arg.Length(ArgCount);
		for (int i=0; i<ArgCount; i++)
		{
			Arg[i] = Resolve();
		}
	
		auto p = LStringToDomProp(sName);
		if (p == ObjType)
		{
			*Dst = LVariant::TypeToString(Dom->Type);
		}
		else switch (Dom->Type)
		{
			case GV_DOM:
			case GV_STREAM:
			case GV_LSURFACE:
			{
				auto *dom = Dom->CastDom();
				CheckParam(dom);
				auto Ret = dom->CallMethod(sName, Arg);
				if (!Ret)
				{
					Dst->Empty();
					if (Log)
						Log->Print("%s IDomCall warning: %s(...) failed.\n",
									Code->AddrToSourceRef(CurrentScriptAddress),
									sName);
					Status = ScriptWarning;
				}
				break;
			}
			case GV_DATETIME:
			{
				CheckParam(Dom->Value.Date);
				auto Ret = Dom->Value.Date->CallMethod(sName, Dst, Arg);
				if (!Ret)
				{
					Dst->Empty();
					if (Log)
						Log->Print("%s IDomCall warning: %s(...) failed.\n",
									Code->AddrToSourceRef(CurrentScriptAddress),
									sName);
					Status = ScriptWarning;
				}
				break;
			}
			case GV_LIST:
			{
				CheckParam(Dom->Value.Lst);
				switch (p)
				{
					case ObjLength:
					{
						*Dst = (int64)Dom->Value.Lst->Length();
						break;
					}
					case ContainerAdd:
					{
						if (Arg.Length() > 0 &&
							Arg[0])
						{
							auto Index = Arg.Length() > 1 ? Arg[1]->CastInt32() : -1;

							auto v = new LVariant;
							*v = *Arg[0];
							Dom->Value.Lst->Insert(v, Index);
						}
						break;
					}
					case ContainerDelete:
					{
						for (unsigned i=0; i<Arg.Length(); i++)
						{
							auto Idx = Arg[i];
							if (Idx)
							{
								auto n = Arg[i]->CastInt32();
								auto Elem = Dom->Value.Lst->ItemAt(n);
								if (Elem)
								{
									Dom->Value.Lst->Delete(Elem);
									DeleteObj(Elem);
								}
							}
						}
						break;
					}
					case ContainerHasKey:
					{
						if (Arg.Length() > 0 && Arg[0])
						{
							auto Index = Arg[0]->CastInt32();
							*Dst = (bool) (Index >= 0 && Index < (int)Dom->Value.Lst->Length());
						}
						else
						{
							*Dst = false;
						}
						break;
					}
					case ContainerHasItem:
					{
						bool found = false;
						if (Arg.Length() > 0 && Arg[0])
						{
							auto item = Arg[0];
							for (auto v: *Dom->Value.Lst)
							{
								if (*v == *item)
								{
									found = true;
									break;
								}
							}
						}
						*Dst = found;
						break;
					}
					case ContainerSort:
					{
						LVariant *param = Arg.Length() > 0 ? Arg[0] : NULL;
						Dom->Value.Lst->Sort([param](auto a, auto b)
							{
								return LVariantCmp(a, b, param);
							});
						break;
					}
					default:
					{
						Dst->Empty();
						if (Log)
							Log->Print(	"%s IDomCall warning: Unexpected list member '%s'.\n",
										Code->AddrToSourceRef(CurrentScriptAddress),
										sName);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			case GV_HASHTABLE:
			{
				CheckParam(Dom->Value.Hash);
				switch (p)
				{
					case ObjLength:
					{
						*Dst = Dom->Value.Hash->Length();
						break;
					}
					case ContainerAdd:
					{
						if (Arg.Length() == 2 &&
							Arg[0] &&
							Arg[1])
						{
							char *Key = Arg[1]->Str();
							if (Key)
							{
								LVariant *v = new LVariant;
								*v = *Arg[0];
								Dom->Value.Hash->Add(Key, v);
							}
						}
						break;
					}
					case ContainerDelete:
					{
						if (Arg.Length() == 1 &&
							Arg[0])
						{
							char *Key = Arg[0]->Str();
							if (Key)
							{
								LVariant *v = (LVariant*) Dom->Value.Hash->Find(Key);
								if (v)
								{
									Dom->Value.Hash->Delete(Key);
									delete v;
								}
							}
						}
						break;
					}
					case ContainerHasKey:
					{
						if (Arg.Length() > 0 && Arg[0])
						{
							char *Key = Arg[0]->Str();
							*Dst = (bool) (Dom->Value.Hash->Find(Key) != NULL);
						}
						else
						{
							*Dst = false;
						}
						break;
					}
					case ContainerHasItem:
					{
						bool found = false;
						if (Arg.Length() > 0 && Arg[0])
						{
							auto item = Arg[0];
							for (auto p: *Dom->Value.Hash)
							{
								if (*p.value == *item)
								{
									found = true;
									break;
								}
							}
						}
						*Dst = found;
						break;
					}
					default:
					{
						Dst->Empty();
						if (Log)
							Log->Print("%s IDomCall warning: Unexpected hashtable member '%s'.\n",
										Code->AddrToSourceRef(CurrentScriptAddress),
										sName);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			case GV_BINARY:
			{
				switch (p)
				{
					default:
						break;
					case ObjLength:
						*Dst = Dom->Value.Binary.Length;
						break;
				}
				break;
			}
			case GV_STRING:
			case GV_LSTRING:
			{
				if (Arg.Length() > 0 && !Arg[0])
				{
					Dst->Empty();
					break;
				}

				switch (p)
				{
					case ObjLength:
					{
						char *s = Dom->Str();
						*Dst = (int) (s ? strlen(s) : 0);
						break;
					}
					case StrJoin:
					{
						switch (Arg[0]->Type)
						{
							case GV_LIST:
							{
								LStringPipe p(256);
								List<LVariant> *Lst = Arg[0]->Value.Lst;
								const char *Sep = Dom->CastString();
								auto It = Lst->begin();
								LVariant *v = *It;
								if (v)
								{
									LVariant Tmp = *v;
									p.Print("%s", Tmp.CastString());
									while ((v = *(++It)))
									{
										Tmp = *v;
										p.Print("%s%s", Sep, Tmp.CastString());
									}
								}
								Dst->OwnStr(p.NewStr());
								break;
							}
							default:
							{
								*Dst = *Arg[0];
								Dst->CastString();
								break;
							}
						}
						break;
					}
					case StrSplit:
					{
						const char *Sep = Arg[0]->Str();
						if (!Sep)
						{
							Dst->Empty();
							break;
						}
					
						LVariant Tmp;
						if (Dst == Dom)
						{
							Tmp = *Dom;
							Dom = &Tmp;
						}

						Dst->SetList();
					
						size_t SepLen = strlen(Sep);
						int MaxSplit = Arg.Length() > 1 ? Arg[1]->CastInt32() : -1;
						const char *c = Dom->CastString();
						while (c && *c)
						{
							if (MaxSplit > 0 && (int)Dst->Value.Lst->Length() >= MaxSplit)
								break;

							const char *next = strstr(c, Sep);
							if (!next)
								break;
						
							LVariant *v = new LVariant;
							v->OwnStr(NewStr(c, next - c));
							Dst->Value.Lst->Insert(v);
						
							c = next + SepLen;
						}

						if (c && *c)
						{
							LVariant *v = new LVariant;
							v->OwnStr(NewStr(c));
							Dst->Value.Lst->Insert(v);
						}
						break;
					}
					case StrSplitDelimit:
					{
						const char *Sep = Arg[0]->Str();
						if (!Sep)
						{
							Dst->Empty();
							break;
						}
					
						LVariant Tmp;
						if (Dst == Dom)
						{
							Tmp = *Dom;
							Dom = &Tmp;
						}

						Dst->SetList();
					
						int MaxSplit = Arg.Length() > 1 ? Arg[1]->CastInt32() : -1;
						const char *c = Dom->CastString();
						while (c && *c)
						{
							if (MaxSplit > 0 && (int)Dst->Value.Lst->Length() >= MaxSplit)
								break;

							const char *next = c;
							while (*next && !strchr(Sep, *next))
								next++;
						
							LVariant *v = new LVariant;
							v->OwnStr(NewStr(c, next - c));
							Dst->Add(v);
						
							for (c = next; *c && strchr(Sep, *c); c++)
								;
						}

						if (c && *c)
							Dst->Add(new LVariant(c));
						break;
					}								
					case StrFind:
					{
						const char *s = Dom->Str();
						if (!s)
						{
							*Dst = -1;
							break;
						}

						ssize_t sLen = Strlen(s);
						auto sub = Arg[0]->Str();
						auto start = Arg.Length() > 1 ? Arg[1]->CastInt32() : 0;
						auto end = Arg.Length() > 2   ? Arg[2]->CastInt32() : -1;								

						if (start >= sLen)
						{
							*Dst = -1;
							break;
						}
						char *sStart = (char*)s + start;
						char *pos;
						if (end >= 0)
							pos = Strnstr(sStart, sub, end);
						else
							pos = Strstr(sStart, sub);

						if (pos)
							*Dst = (int64) (pos - s);
						else
							*Dst = -1;
						break;
					}
					case StrRfind:
					{
						const char *s = Dom->Str();
						if (!s)
						{
							*Dst = -1;
							break;
						}

						ssize_t sLen = strlen(s);
						auto sub = Arg[0]->Str();
						auto start_idx = Arg.Length() > 1 ? Arg[1]->CastInt32() : 0;
						auto end_idx = Arg.Length()   > 2 ? Arg[2]->CastInt32() : -1;								

						if (start_idx >= sLen)
						{
							*Dst = -1;
							break;
						}
						auto sublen = Strlen(sub);
						auto cur = s + start_idx;
						auto end = end_idx >= 0 ? cur + end_idx : NULL;
						const char *pos = NULL;
						while (true)
						{
							cur =	(end)
									?
									Strnstr(cur, sub, end - cur)
									:
									Strstr(cur, sub);
							if (cur)
							{
								pos = cur;
								cur += sublen;
							}
							else break;
						}
					
						if (pos)
							*Dst = (int64) (pos - s);
						else
							*Dst = -1;
						break;
					}
					case StrLower:
					{
						if (Dst != Dom)
							*Dst = Dom->CastString();
					
						StrLwr(Dst->Str());
						break;
					}
					case StrUpper:
					{
						if (Dst != Dom)
							*Dst = Dom->CastString();

						StrUpr(Dst->Str());
						break;
					}
					case StrStrip:
					{
						auto s = Dom->Str();
						if (s)
						{
							const char *Delimit = Arg.Length() > 0 ? Arg[0]->Str() : NULL;
							if (!Delimit)
								Delimit = LWhiteSpace;

							auto start = s;
							auto end = s + Strlen(s);
							while (start < end && strchr(Delimit, *start))
								start++;

							while (end > start && strchr(Delimit, end[-1]))
								end--;
						
							Dst->OwnStr(NewStr(start, end - start));
						}
						else Dst->Empty();
						break;
					}
					case StrSub:
					{
						auto s = Dom->Str();
						if (s)
						{
							ssize_t Start = Arg.Length() > 0 ? Arg[0]->CastInt32() : 0;
							ssize_t End = Arg.Length() > 1 ? Arg[1]->CastInt32() : -1;
							ssize_t Len = strlen(s);
							if (End < 0 || End > Len)
								End = Len;
							if (Start < 0)
								Start = 0;
							if (Start <= End)
								Dst->OwnStr(NewStr(s + Start, End - Start));
							else
								Dst->Empty();
						}
						else Dst->Empty();
						break;
					}
					default:
					{
						Dst->Empty();
						if (Log)
							Log->Print("%p IDomCall warning: Unexpected string member %s (%s:%i).\n",
										CurrentScriptAddress,
										sName,
										_FL);
						Status = ScriptWarning;
						break;
					}
				}
				break;
			}
			default:
			{
				const char *Type = LVariant::TypeToString(Dom->Type);
				char t[32];
				if (!Type)
				{
					sprintf_s(t, sizeof(t), "UnknownType(%i)", Dom->Type);
					Type = t;
				}
			
				Dst->Empty();
				if (Log)
				{
					Log->Print("%s IDomCall warning: Unexpected type %s (Src=%s:%i IP=0x%x).\n",
								Code->AddrToSourceRef(CurrentScriptAddress),
								Type,
								_FL,
								CurrentScriptAddress);
				}
				Status = ScriptWarning;
				break;
			}
		}

		ON_EXCEPTION(Arg);

	#else

		LVariant *Count = NULL;
		CheckOperand(sizeof(LVarRef));
		LVarRef CountRef = LScriptRead<LVarRef>(c.u8);
		switch (CountRef.Scope)
		{
			case SCOPE_GLOBAL:
				Count = &Code->Globals[CountRef.Index];
				c.u8 += sizeof(CountRef);
				break;
			default:
				OnException(_FL, CurrentScriptAddress, "Unsupported scope.");
				return ScriptError;
		}
	
		int Args = Count->CastInt32();
		CheckOperand(Args * sizeof(LVarRef));
		for (int i=0; i<Args; i++)
		{
			#if VM_DECOMP
			if (Log)
				Log->Print("%s%s", i ? ", " : "", LScriptRead<LVarRef>(c.u8).GetStr());
			#endif
			c.u8 += sizeof(LVarRef);
		}
		if (!Complete) break;
		#if VM_DECOMP
			if (Log)
				Log->Print(")\n");
		#endif

	#endif
	if (!Complete) break;
	break;
}
case IBreakPoint:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Debugger\n", CurrentScriptAddress-1);
	#elif VM_EXECUTE
	OnException(_FL, CurrentScriptAddress-1, "ShowDebugger");
	return ScriptWarning;
	#endif
	if (!Complete) break;
	break;
}
case IDebug:
{
	bool Complete = true;
	#if VM_DECOMP
	if (Log)
		Log->Print("%p Debugger\n", CurrentScriptAddress-1);
	#elif VM_EXECUTE
		#ifdef WINDOWS
			__debugbreak();
		#elif defined MAC
			__builtin_trap();
		#elif defined HAIKU
			debugger("Lgi script debugger instruction");
		#elif defined LINUX
			Gtk::raise(SIGINT);
		#elif defined HAIKU
			debugger("Lgi script debugger instruction");
		#else
			#warning "Not impl."
		#endif
	#endif
	if (!Complete) break;
	break;
}

#undef Resolve
#undef LResolveRef