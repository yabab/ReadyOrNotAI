"""Render CUE4Parse JSON (from assetdump) as compact text, including Blueprint bytecode as pseudo-code.

Usage: python -I bp2txt.py <jsonRoot> <outDir>
"""
import json
import os
import sys


def short(ref):
    if ref is None:
        return "None"
    if isinstance(ref, dict):
        n = ref.get("ObjectName") or ref.get("AssetPathName") or ""
        if "'" in n:
            n = n.split("'", 1)[1].rstrip("'")
        return n
    return str(ref)


def varname(v):
    if v is None:
        return "?"
    if "Property" in v and isinstance(v["Property"], dict):
        return v["Property"].get("Name", "?")
    if "Path" in v:
        return ".".join(v["Path"])
    if "Name" in v:
        return v["Name"]
    return json.dumps(v)[:60]


BINARY = {
    "Greater_DoubleDouble": ">", "Less_DoubleDouble": "<", "GreaterEqual_DoubleDouble": ">=",
    "LessEqual_DoubleDouble": "<=", "EqualEqual_DoubleDouble": "==", "NotEqual_DoubleDouble": "!=",
    "Greater_IntInt": ">", "Less_IntInt": "<", "GreaterEqual_IntInt": ">=", "LessEqual_IntInt": "<=",
    "EqualEqual_IntInt": "==", "NotEqual_IntInt": "!=", "Add_IntInt": "+", "Subtract_IntInt": "-",
    "Add_DoubleDouble": "+", "Subtract_DoubleDouble": "-", "Multiply_DoubleDouble": "*",
    "Divide_DoubleDouble": "/", "Multiply_IntInt": "*", "Divide_IntInt": "/", "BooleanAND": "&&",
    "BooleanOR": "||", "EqualEqual_ByteByte": "==", "NotEqual_ByteByte": "!=",
    "EqualEqual_ObjectObject": "==", "NotEqual_ObjectObject": "!=", "EqualEqual_NameName": "==",
    "EqualEqual_BoolBool": "==", "NotEqual_BoolBool": "!=",
}


def expr(e):
    if e is None:
        return "None"
    if not isinstance(e, dict):
        return str(e)
    t = e.get("Token", "")
    if t in ("EX_LocalVariable", "EX_InstanceVariable", "EX_LocalOutVariable", "EX_DefaultVariable",
             "EX_ClassSparseDataVariable"):
        return varname(e.get("Variable"))
    if t in ("EX_FinalFunction", "EX_LocalFinalFunction", "EX_CallMath", "EX_VirtualFunction",
             "EX_LocalVirtualFunction"):
        fn = e.get("Function") or e.get("VirtualFunctionName")
        name = short(fn) if isinstance(fn, dict) else str(fn)
        args = [expr(p) for p in e.get("Parameters", [])]
        base = name.split(":")[-1]
        if base in BINARY and len(args) == 2:
            return f"({args[0]} {BINARY[base]} {args[1]})"
        if base == "Not_PreBool" and len(args) == 1:
            return f"!{args[0]}"
        return f"{name.replace(':', '::')}({', '.join(args)})"
    if t in ("EX_Context", "EX_Context_FailSilent", "EX_ClassContext", "EX_InterfaceContext"):
        if "ContextExpression" in e:
            return f"{expr(e.get('ObjectExpression'))}->{expr(e.get('ContextExpression'))}"
        return expr(e.get("InterfaceValue") or e.get("ObjectExpression"))
    if t in ("EX_DynamicCast", "EX_MetaCast", "EX_ObjToInterfaceCast", "EX_CrossInterfaceCast",
             "EX_InterfaceToObjCast"):
        return f"Cast<{short(e.get('Class') or e.get('ClassPtr') or e.get('InterfaceClass'))}>({expr(e.get('Target') or e.get('TargetExpression'))})"
    if t == "EX_Cast":
        return expr(e.get("Target"))
    if t == "EX_PrimitiveCast":
        return f"cast({expr(e.get('Target') or e.get('TargetExpression'))})"
    if t in ("EX_True",):
        return "true"
    if t == "EX_False":
        return "false"
    if t in ("EX_NoObject", "EX_NoInterface"):
        return "None"
    if t == "EX_Self":
        return "self"
    if t == "EX_Nothing":
        return ""
    if t in ("EX_IntZero",):
        return "0"
    if t == "EX_IntOne":
        return "1"
    if t == "EX_ObjectConst":
        return short(e.get("Value"))
    if t == "EX_StructConst":
        return f"{short(e.get('Struct'))}{{{', '.join(expr(p) for p in e.get('Properties', []))}}}"
    if t in ("EX_SetArray",):
        return f"[{', '.join(expr(p) for p in e.get('Elements', []))}]"
    if t == "EX_ArrayGetByRef":
        return f"{expr(e.get('ArrayVariable'))}[{expr(e.get('ArrayIndex'))}]"
    if t == "EX_StructMemberContext":
        return f"{expr(e.get('StructExpression'))}.{varname(e.get('Property'))}"
    if t == "EX_SwitchValue":
        cases = ", ".join(f"{expr(c.get('CaseIndexValueTerm'))}: {expr(c.get('CaseTerm'))}" for c in e.get("Cases", []))
        return f"switch({expr(e.get('IndexTerm'))}){{{cases}, default: {expr(e.get('DefaultTerm'))}}}"
    if "Value" in e:
        v = e["Value"]
        return json.dumps(v) if not isinstance(v, str) else repr(v)
    return t + (":" + json.dumps({k: v for k, v in e.items() if k not in ("Token", "StatementIndex")})[:120])


def stmt(s):
    t = s.get("Token", "")
    if t in ("EX_Let", "EX_LetBool", "EX_LetObj", "EX_LetWeakObjPtr", "EX_LetDelegate",
             "EX_LetMulticastDelegate"):
        var = s.get("Variable") or s.get("Assignment") or s.get("VariableExpression")
        val = s.get("Expression") or s.get("AssigningExpression") or s.get("AssignmentExpression")
        return f"{expr(var)} = {expr(val)}"
    if t in ("EX_LetValueOnPersistentFrame",):
        return f"persist.{varname(s.get('DestinationProperty'))} = {expr(s.get('AssignmentExpression'))}"
    if t == "EX_Jump":
        return f"goto {s.get('CodeOffset')}"
    if t == "EX_JumpIfNot":
        return f"if not ({expr(s.get('BooleanExpression'))}) goto {s.get('CodeOffset')}"
    if t == "EX_ComputedJump":
        return f"goto [{expr(s.get('CodeOffsetExpression'))}]"
    if t == "EX_Return":
        return f"return {expr(s.get('Expression'))}".rstrip()
    if t == "EX_PushExecutionFlow":
        return f"push {s.get('PushingAddress')}"
    if t == "EX_PopExecutionFlow":
        return "pop"
    if t == "EX_PopExecutionFlowIfNot":
        return f"if not ({expr(s.get('BooleanExpression'))}) pop"
    if t in ("EX_EndOfScript", "EX_Tracepoint", "EX_WireTracepoint"):
        return None
    return expr(s)


def props(d, indent="    "):
    out = []
    for k, v in (d or {}).items():
        if k in ("UberGraphFrame",):
            continue
        out.append(f"{indent}{k} = {json.dumps(compact(v))}")
    return out


def compact(v):
    if isinstance(v, dict):
        if "ObjectName" in v:
            return short(v)
        return {k: compact(x) for k, x in v.items()}
    if isinstance(v, list):
        return [compact(x) for x in v]
    return v


def render(exports):
    out = []
    for ex in exports:
        typ, name = ex.get("Type"), ex.get("Name")
        if typ == "Function":
            params = [c.get("Name") for c in ex.get("ChildProperties", []) if "Parm" in str(c.get("PropertyFlags", ""))]
            out.append(f"\nfunction {name}({', '.join(params)})  [{ex.get('FunctionFlags', '')}]")
            for s in ex.get("ScriptBytecode", []):
                line = stmt(s)
                if line is not None:
                    out.append(f"  {s.get('StatementIndex'):5}: {line}")
        elif typ and typ.endswith("GeneratedClass"):
            out.append(f"\nclass {name} : {short(ex.get('SuperStruct'))}")
            for c in ex.get("ChildProperties", []):
                if c.get("Name") != "UberGraphFrame":
                    out.append(f"    var {c.get('Type')} {c.get('Name')}")
        else:
            outer = ex.get("Outer")
            out.append(f"\nobject {name} : {typ}" + (f"  (in {short(outer)})" if outer else ""))
            out.extend(props(ex.get("Properties")))
            for k in ("Rows",):
                if k in ex:
                    for rn, row in ex[k].items():
                        out.append(f"    row {rn} = {json.dumps(compact(row))}")
    return "\n".join(out) + "\n"


def main():
    root, dst = sys.argv[1], sys.argv[2]
    n = 0
    for base, _dirs, files in os.walk(root):
        for f in files:
            if not f.endswith(".json"):
                continue
            p = os.path.join(base, f)
            with open(p, encoding="utf-8") as fh:
                data = json.load(fh)
            q = os.path.join(dst, os.path.relpath(p, root))[:-5] + ".txt"
            os.makedirs(os.path.dirname(q), exist_ok=True)
            with open(q, "w", encoding="utf-8") as fh:
                fh.write(render(data))
            n += 1
    print(f"rendered {n}")


if __name__ == "__main__":
    main()
