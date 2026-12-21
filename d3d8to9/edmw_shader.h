#pragma once

#include <vector>
#include "d3d8types.hpp"

struct EdmwDecl
{
	D3DVERTEXELEMENT9 elems[33];
	DWORD inputs[32];
	UINT count;
	struct Def
	{
		DWORD reg;
		DWORD bits[4];
	};
	Def defs[32];
	UINT def_count;
	// D3D8 stream index to the packed D3D9 stream. 0xFF means the declaration
	// does not read that stream. Gaps are packed because a missing stream in
	// the middle drops the later one.
	BYTE d3d9_stream[4];
};

bool edmw_parse_decl(const DWORD *decl, EdmwDecl *out);
bool edmw_translate_vs(const EdmwDecl *decl, const DWORD *function, std::vector<DWORD> &out);
bool edmw_translate_ps(const DWORD *function, std::vector<DWORD> &out);
