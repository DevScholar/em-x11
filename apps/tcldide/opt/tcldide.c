#include <tcl.h>
#include <string.h>
#include <stdarg.h>
#include <emscripten.h>

static const char* _valTypes[] = {
    "void",
    "array",
    "string", 
    "int", 
    "double", 
    "bool",
    (const char*)NULL
};

enum _valTypesEnum
{
    EMTCL_VOID,
    EMTCL_ARRAY,
    EMTCL_STRING,
    EMTCL_INT,
    EMTCL_DOUBLE,
    EMTCL_BOOL
};


static int 
DomCmd(ClientData clientData, Tcl_Interp *interp, int objc, Tcl_Obj *CONST objv[])
{
	char *argsHelp = "attr|css selector key val";
	if (objc != 5) {
		Tcl_WrongNumArgs(interp, 1, objv, argsHelp);
		return TCL_ERROR;
	}

	const char *action   = Tcl_GetString(objv[1]);
	const char *selector = Tcl_GetString(objv[2]);
	const char *key      = Tcl_GetString(objv[3]);
	const char *val      = Tcl_GetString(objv[4]);

	Tcl_Obj *res;

	if (strcmp(action, "attr") != 0 && strcmp(action, "css") != 0) {
		res = Tcl_NewStringObj("Action must be attr or css", -1);
		Tcl_SetObjResult(interp, res);
		return TCL_ERROR;
	}

	// TODO: always catch errors
	int numChanged = EM_ASM_INT({
		var action   = UTF8ToString($0);
		var selector = UTF8ToString($1);
		var key      = UTF8ToString($2);
		var val      = UTF8ToString($3);
		var elts = document.querySelectorAll(selector);
		for (var i = 0; i < elts.length; i++) {
			if (action === "attr") {
				elts[i][key] = val;
			} else {
				elts[i].style[key] = val;
			}
		}
		return elts.length;
	}, action, selector, key, val);

	res = Tcl_NewIntObj(numChanged);
	Tcl_SetObjResult(interp, res);
	return TCL_OK;
}

/*
 * Call a JS function via EM_ASM, marshaling the arg from wasm heap to JS
 * and the return value from JS back to wasm heap (for string/array).
 *
 * fcnIdx is an index into Module.tcldideFuncs[], a JS array populated by
 * tcldide.registerJsFunc(fn) on the JS side.  This avoids addFunction and
 * its WebAssembly table-growth / signature-string limitations: real JS
 * strings flow in and out without the caller ever touching UTF8ToString.
 */
static int
JsCallCmd(ClientData clientData, Tcl_Interp *interp, int objc, Tcl_Obj *CONST objv[])
{
    int fcnIdx, retTypeN, argTypeN;

    if (objc < 4) {
        Tcl_WrongNumArgs(interp, 1, objv,
                         "fcnIndex returnType argType ?arg1 arg2 ...?");
        return TCL_ERROR;
    }

    if (Tcl_GetIntFromObj(interp, objv[1], &fcnIdx) != TCL_OK) {
        Tcl_SetObjResult(interp,
                         Tcl_NewStringObj("first argument must be a function index", -1));
        return TCL_ERROR;
    }

    if (Tcl_GetIndexFromObj(interp, objv[2], _valTypes, "return type",
                            TCL_EXACT, &retTypeN) != TCL_OK)
        return TCL_ERROR;

    if (Tcl_GetIndexFromObj(interp, objv[3], _valTypes, "argument type",
                            TCL_EXACT, &argTypeN) != TCL_OK)
        return TCL_ERROR;

    /* ---- void arg (no argument) ---- */
    if (argTypeN == EMTCL_VOID) {
        if (objc != 4) {
            Tcl_SetObjResult(interp, Tcl_NewStringObj(
                "no argument expected for void argType", -1));
            return TCL_ERROR;
        }
        if (retTypeN == EMTCL_VOID) {
            EM_ASM({ Module.tcldideFuncs[$0](); }, fcnIdx);
            return TCL_OK;
        }
        if (retTypeN == EMTCL_INT || retTypeN == EMTCL_BOOL) {
            int result = EM_ASM_INT({ return Module.tcldideFuncs[$0](); }, fcnIdx);
            Tcl_SetObjResult(interp, Tcl_NewIntObj(result));
            return TCL_OK;
        }
        if (retTypeN == EMTCL_DOUBLE) {
            double result = EM_ASM_DOUBLE({ return Module.tcldideFuncs[$0](); }, fcnIdx);
            Tcl_SetObjResult(interp, Tcl_NewDoubleObj(result));
            return TCL_OK;
        }
        /* string / array return */
        int ptr = EM_ASM_INT({
            var output = Module.tcldideFuncs[$0]();
            if (output === null || output === undefined) return 0;
            var len = lengthBytesUTF8(output) + 1;
            var buf = _malloc(len);
            stringToUTF8(output, buf, len);
            return buf;
        }, fcnIdx);
        Tcl_SetObjResult(interp, Tcl_NewStringObj((const char*)ptr, -1));
        return TCL_OK;
    }

    /* ---- multi-arg: pack remaining args as a Tcl list string ---- */
    if (objc > 5) {
        if (argTypeN != EMTCL_STRING && argTypeN != EMTCL_ARRAY) {
            Tcl_SetObjResult(interp, Tcl_NewStringObj(
                "multi-argument form requires argType 'string' or 'array'", -1));
            return TCL_ERROR;
        }
        Tcl_Obj *packed = Tcl_NewListObj(objc - 4,
                                         (Tcl_Obj *CONST *)(objv + 4));
        Tcl_IncrRefCount(packed);
        const char *packedStr = Tcl_GetString(packed);

        if (retTypeN == EMTCL_VOID) {
            EM_ASM({ Module.tcldideFuncs[$0](UTF8ToString($1)); },
                    fcnIdx, packedStr);
        } else if (retTypeN == EMTCL_INT || retTypeN == EMTCL_BOOL) {
            int result = EM_ASM_INT({
                return Module.tcldideFuncs[$0](UTF8ToString($1));
            }, fcnIdx, packedStr);
            Tcl_SetObjResult(interp, Tcl_NewIntObj(result));
        } else if (retTypeN == EMTCL_DOUBLE) {
            double result = EM_ASM_DOUBLE({
                return Module.tcldideFuncs[$0](UTF8ToString($1));
            }, fcnIdx, packedStr);
            Tcl_SetObjResult(interp, Tcl_NewDoubleObj(result));
        } else {
            int ptr = EM_ASM_INT({
                var fn = Module.tcldideFuncs[$0];
                var output = fn(UTF8ToString($1));
                if (output === null || output === undefined) return 0;
                var len = lengthBytesUTF8(output) + 1;
                var buf = _malloc(len);
                stringToUTF8(output, buf, len);
                return buf;
            }, fcnIdx, packedStr);
            Tcl_SetObjResult(interp, Tcl_NewStringObj((const char*)ptr, -1));
        }

        Tcl_DecrRefCount(packed);
        return TCL_OK;
    }

    /* ---- single arg ---- */
    if (objc != 5) {
        Tcl_WrongNumArgs(interp, 1, objv,
                         "fcnIndex returnType argType arg");
        return TCL_ERROR;
    }

    switch (argTypeN) {

    case EMTCL_INT:
    case EMTCL_BOOL: {
        int val;
        if (Tcl_GetIntFromObj(interp, objv[4], &val) != TCL_OK)
            return TCL_ERROR;
        if (retTypeN == EMTCL_VOID) {
            EM_ASM({ Module.tcldideFuncs[$0]($1); }, fcnIdx, val);
        } else if (retTypeN == EMTCL_INT || retTypeN == EMTCL_BOOL) {
            int result = EM_ASM_INT({
                return Module.tcldideFuncs[$0]($1);
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewIntObj(result));
        } else if (retTypeN == EMTCL_DOUBLE) {
            double result = EM_ASM_DOUBLE({
                return Module.tcldideFuncs[$0]($1);
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewDoubleObj(result));
        } else {
            int ptr = EM_ASM_INT({
                var fn = Module.tcldideFuncs[$0];
                var output = fn($1);
                if (output === null || output === undefined) return 0;
                var len = lengthBytesUTF8(output) + 1;
                var buf = _malloc(len);
                stringToUTF8(output, buf, len);
                return buf;
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewStringObj((const char*)ptr, -1));
        }
        return TCL_OK;
    }

    case EMTCL_DOUBLE: {
        double val;
        if (Tcl_GetDoubleFromObj(interp, objv[4], &val) != TCL_OK)
            return TCL_ERROR;
        if (retTypeN == EMTCL_VOID) {
            EM_ASM({ Module.tcldideFuncs[$0]($1); }, fcnIdx, val);
        } else if (retTypeN == EMTCL_INT || retTypeN == EMTCL_BOOL) {
            int result = EM_ASM_INT({
                return Module.tcldideFuncs[$0]($1);
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewIntObj(result));
        } else if (retTypeN == EMTCL_DOUBLE) {
            double result = EM_ASM_DOUBLE({
                return Module.tcldideFuncs[$0]($1);
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewDoubleObj(result));
        } else {
            int ptr = EM_ASM_INT({
                var fn = Module.tcldideFuncs[$0];
                var output = fn($1);
                if (output === null || output === undefined) return 0;
                var len = lengthBytesUTF8(output) + 1;
                var buf = _malloc(len);
                stringToUTF8(output, buf, len);
                return buf;
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewStringObj((const char*)ptr, -1));
        }
        return TCL_OK;
    }

    case EMTCL_STRING:
    case EMTCL_ARRAY:
    default: {
        const char* val = Tcl_GetString(objv[4]);
        if (retTypeN == EMTCL_VOID) {
            EM_ASM({ Module.tcldideFuncs[$0](UTF8ToString($1)); },
                    fcnIdx, val);
        } else if (retTypeN == EMTCL_INT || retTypeN == EMTCL_BOOL) {
            int result = EM_ASM_INT({
                return Module.tcldideFuncs[$0](UTF8ToString($1));
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewIntObj(result));
        } else if (retTypeN == EMTCL_DOUBLE) {
            double result = EM_ASM_DOUBLE({
                return Module.tcldideFuncs[$0](UTF8ToString($1));
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewDoubleObj(result));
        } else {
            int ptr = EM_ASM_INT({
                var fn = Module.tcldideFuncs[$0];
                var input = UTF8ToString($1);
                var output = fn(input);
                if (output === null || output === undefined) return 0;
                var len = lengthBytesUTF8(output) + 1;
                var buf = _malloc(len);
                stringToUTF8(output, buf, len);
                return buf;
            }, fcnIdx, val);
            Tcl_SetObjResult(interp, Tcl_NewStringObj((const char*)ptr, -1));
        }
        return TCL_OK;
    }

    }
}


static void
TcldideDeleteNamespace(ClientData clientData)
{
}

int
Tcldide_Init(Tcl_Interp* interp)
{
    Tcl_Namespace* tcldideNs = NULL;

    EM_ASM(
        if (!Module.tcldideFuncs) Module.tcldideFuncs = [];
    );

    /* commands initialization */
    tcldideNs = Tcl_CreateNamespace(interp, "::tcldide", NULL, TcldideDeleteNamespace);
    Tcl_CreateObjCommand(interp, 
                         "::tcldide::dom", 
                         DomCmd, 
                         (ClientData) NULL, 
                         (Tcl_CmdDeleteProc *) NULL);
    Tcl_CreateObjCommand(interp, 
                         "::tcldide::jscall", 
                         JsCallCmd, 
                         (ClientData) NULL, 
                         (Tcl_CmdDeleteProc *) NULL);

    Tcl_Export(interp, tcldideNs, "dom", 0);
    Tcl_Export(interp, tcldideNs, "jscall", 0);
    Tcl_PkgProvide(interp, "tcldide", "1.0.0");
    return TCL_OK;
}

