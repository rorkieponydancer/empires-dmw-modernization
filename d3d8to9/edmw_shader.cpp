#include "edmw_shader.h"
#include "edmw_log.h"

#include <string.h>

extern "C" int edmw_fow_vis(void);

static unsigned reg_type(DWORD token);
static unsigned reg_num(DWORD token);
static int params_for(unsigned opcode, int pixel, unsigned minor);

/* Shaders that fog with min(v2.x, distance) keep the visibility byte and
   drop the distance term. v2 is still remapped after this. */
static int edmw_fow_vis_fog(std::vector<DWORD> &body)
{
	size_t i = 1;
	int n = 0;
	if (body.empty() || !edmw_fow_vis())
		return 0;
	while (i < body.size())
	{
		const DWORD tok = body[i];
		const unsigned op = tok & 0xFFFFu;
		int np;
		int src;
		if (tok == 0x0000FFFFu)
			break;
		if (op == D3DSIO_COMMENT)
		{
			i += 1u + ((tok >> 16) & 0x7FFFu);
			continue;
		}
		np = params_for(op, 0, body[0] & 0xFFu);
		if (np < 0 || i + 1u + static_cast<unsigned>(np) > body.size())
			break;
		src = 0;
		if (op == D3DSIO_MIN && np >= 3 &&
		    reg_type(body[i + 1]) == D3DSPR_RASTOUT &&
		    reg_num(body[i + 1]) == D3DSRO_FOG)
		{
			for (int s = 2; s <= np; s++)
			{
				if (reg_type(body[i + static_cast<size_t>(s)]) == D3DSPR_INPUT &&
				    reg_num(body[i + static_cast<size_t>(s)]) == 2u)
				{
					src = s;
					break;
				}
			}
		}
		if (src > 0)
		{
			const DWORD dest = body[i + 1];
			const DWORD v2 = body[i + static_cast<size_t>(src)];
			body[i] = (tok & ~0xFFFFu & ~D3DSI_INSTLENGTH_MASK) | D3DSIO_MOV | (2u << 24);
			body[i + 1] = dest;
			body[i + 2] = v2;
			body.erase(body.begin() + static_cast<std::ptrdiff_t>(i + 3),
				body.begin() + static_cast<std::ptrdiff_t>(i + 1u + static_cast<unsigned>(np)));
			n++;
			i += 3;
			continue;
		}
		i += 1u + static_cast<unsigned>(np);
	}
	return n;
}

static unsigned reg_type(DWORD token)
{
	return (token & D3DSP_REGTYPE_MASK) >> D3DSP_REGTYPE_SHIFT;
}

static unsigned reg_num(DWORD token)
{
	return token & D3DSP_REGNUM_MASK;
}

static int params_for(unsigned opcode, int pixel, unsigned minor)
{
	switch (opcode)
	{
	case D3DSIO_NOP:
	case D3DSIO_PHASE:
	case D3DSIO_END:
		return 0;
	case D3DSIO_MOV:
	case D3DSIO_RCP:
	case D3DSIO_RSQ:
	case D3DSIO_EXP:
	case D3DSIO_LOG:
	case D3DSIO_FRC:
	case D3DSIO_LIT:
	case D3DSIO_EXPP:
	case D3DSIO_LOGP:
	case D3DSIO_TEXCOORD:
	case D3DSIO_TEXKILL:
	case D3DSIO_TEXDEPTH:
		return opcode == D3DSIO_TEXCOORD || opcode == D3DSIO_TEXKILL || opcode == D3DSIO_TEXDEPTH ? 1 : 2;
	case D3DSIO_TEX:
		return (pixel && minor >= 4) ? 2 : 1;
	case D3DSIO_ADD:
	case D3DSIO_SUB:
	case D3DSIO_MUL:
	case D3DSIO_DP3:
	case D3DSIO_DP4:
	case D3DSIO_MIN:
	case D3DSIO_MAX:
	case D3DSIO_SLT:
	case D3DSIO_SGE:
	case D3DSIO_DST:
	case D3DSIO_M4x4:
	case D3DSIO_M4x3:
	case D3DSIO_M3x4:
	case D3DSIO_M3x3:
	case D3DSIO_M3x2:
	case D3DSIO_TEXBEM:
	case D3DSIO_TEXBEML:
	case D3DSIO_TEXREG2AR:
	case D3DSIO_TEXREG2GB:
	case D3DSIO_TEXREG2RGB:
	case D3DSIO_TEXM3x2PAD:
	case D3DSIO_TEXM3x2TEX:
	case D3DSIO_TEXM3x3PAD:
	case D3DSIO_TEXM3x3TEX:
	case D3DSIO_TEXM3x3VSPEC:
	case D3DSIO_TEXM3x3DIFF:
	case D3DSIO_TEXDP3TEX:
	case D3DSIO_TEXM3x2DEPTH:
	case D3DSIO_TEXDP3:
	case D3DSIO_TEXM3x3:
		return 2 + (opcode <= D3DSIO_M3x2 ? 1 : 0);
	case D3DSIO_MAD:
	case D3DSIO_LRP:
	case D3DSIO_CND:
	case D3DSIO_CMP:
	case D3DSIO_DP2ADD:
		return 4;
	case D3DSIO_BEM:
	case D3DSIO_TEXM3x3SPEC:
		return 3;
	case D3DSIO_DEF:
		return 5;
	case D3DSIO_DCL:
		return 2;
	default:
		return -1;
	}
}

static DWORD matrix_dest(unsigned op, DWORD parm)
{
	DWORD mask = 0;
	if (op == D3DSIO_M4x4 || op == D3DSIO_M3x4)
		mask = D3DSP_WRITEMASK_ALL;
	else if (op == D3DSIO_M4x3 || op == D3DSIO_M3x3)
		mask = D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1 | D3DSP_WRITEMASK_2;
	else if (op == D3DSIO_M3x2)
		mask = D3DSP_WRITEMASK_0 | D3DSP_WRITEMASK_1;
	else
		return parm;
	return (parm & ~D3DSP_WRITEMASK_ALL) | mask;
}

static bool same_reg(DWORD a, DWORD b)
{
	return (a & 0x80000000u) && (b & 0x80000000u) && reg_type(a) == reg_type(b) && reg_num(a) == reg_num(b);
}

static int find_free_temp(const DWORD *function)
{
	bool used[12];
	const DWORD *p;
	memset(used, 0, sizeof used);
	if (!function)
		return 0;
	p = function + 1;
	for (unsigned guard = 0; *p != 0x0000FFFFu && guard < 4096; guard++)
	{
		DWORD tok = *p;
		unsigned op = tok & 0xFFFFu;
		int np;
		int i;
		if (op == D3DSIO_COMMENT)
		{
			p += 1 + ((tok >> 16) & 0x7FFFu);
			continue;
		}
		np = params_for(op, 0, 1);
		if (np < 0)
			break;
		for (i = 1; i <= np && op != D3DSIO_DEF; i++)
		{
			DWORD parm = p[i];
			if ((parm & 0x80000000u) && reg_type(parm) == D3DSPR_TEMP && reg_num(parm) < 12)
				used[reg_num(parm)] = true;
		}
		if (op == D3DSIO_DEF && (p[1] & 0x80000000u) && reg_type(p[1]) == D3DSPR_TEMP && reg_num(p[1]) < 12)
			used[reg_num(p[1])] = true;
		p += 1 + np;
	}
	for (int i = 0; i < 12; i++)
	{
		if (!used[i])
			return i;
	}
	return -1;
}

static void fix_opos(std::vector<DWORD> &code)
{
	size_t hits[64];
	unsigned nhits = 0;
	bool full = false;
	size_t i = 1;
	while (i < code.size())
	{
		DWORD tok = code[i];
		unsigned op = tok & 0xFFFFu;
		int np;
		if (tok == 0x0000FFFFu)
			break;
		if (op == D3DSIO_COMMENT)
		{
			i += 1 + ((tok >> 16) & 0x7FFFu);
			continue;
		}
		np = params_for(op, 0, 1);
		if (np < 0)
			break;
		if (op != D3DSIO_DCL && op != D3DSIO_DEF && np >= 1 && i + 1 < code.size())
		{
			DWORD dest = code[i + 1];
			if ((dest & 0x80000000u) && reg_type(dest) == D3DSPR_RASTOUT && reg_num(dest) == D3DSRO_POSITION)
			{
				if (nhits < 64)
					hits[nhits++] = i + 1;
				if ((dest & D3DSP_WRITEMASK_ALL) == D3DSP_WRITEMASK_ALL)
					full = true;
			}
		}
		i += 1 + np;
	}
	if (nhits && !full)
	{
		for (unsigned h = 0; h < nhits; h++)
			code[hits[h]] = (code[hits[h]] & ~D3DSP_WRITEMASK_ALL) | D3DSP_WRITEMASK_ALL;
	}
}

bool edmw_parse_decl(const DWORD *decl, EdmwDecl *out)
{
	static const BYTE types[][2] =
	{
		{ D3DDECLTYPE_FLOAT1, 4 },
		{ D3DDECLTYPE_FLOAT2, 8 },
		{ D3DDECLTYPE_FLOAT3, 12 },
		{ D3DDECLTYPE_FLOAT4, 16 },
		{ D3DDECLTYPE_D3DCOLOR, 4 },
		{ D3DDECLTYPE_UBYTE4, 4 },
		{ D3DDECLTYPE_SHORT2, 4 },
		{ D3DDECLTYPE_SHORT4, 8 },
		{ D3DDECLTYPE_UBYTE4N, 4 },
		{ D3DDECLTYPE_SHORT2N, 4 },
		{ D3DDECLTYPE_SHORT4N, 8 },
		{ D3DDECLTYPE_USHORT2N, 4 },
		{ D3DDECLTYPE_USHORT4N, 8 },
		{ D3DDECLTYPE_UDEC3, 6 },
		{ D3DDECLTYPE_DEC3N, 6 },
		{ D3DDECLTYPE_FLOAT16_2, 8 },
		{ D3DDECLTYPE_FLOAT16_4, 16 }
	};
	static const BYTE usages[][2] =
	{
		{ D3DDECLUSAGE_POSITION, 0 },
		{ D3DDECLUSAGE_BLENDWEIGHT, 0 },
		{ D3DDECLUSAGE_BLENDINDICES, 0 },
		{ D3DDECLUSAGE_NORMAL, 0 },
		{ D3DDECLUSAGE_PSIZE, 0 },
		{ D3DDECLUSAGE_COLOR, 0 },
		{ D3DDECLUSAGE_COLOR, 1 },
		{ D3DDECLUSAGE_TEXCOORD, 0 },
		{ D3DDECLUSAGE_TEXCOORD, 1 },
		{ D3DDECLUSAGE_TEXCOORD, 2 },
		{ D3DDECLUSAGE_TEXCOORD, 3 },
		{ D3DDECLUSAGE_TEXCOORD, 4 },
		{ D3DDECLUSAGE_TEXCOORD, 5 },
		{ D3DDECLUSAGE_TEXCOORD, 6 },
		{ D3DDECLUSAGE_TEXCOORD, 7 },
		{ D3DDECLUSAGE_POSITION, 1 },
		{ D3DDECLUSAGE_NORMAL, 1 }
	};
	WORD stream = 0;
	WORD offset = 0;
	UINT n = 0;

	if (!decl || !out)
		return false;
	out->count = 0;
	out->def_count = 0;
	for (int s = 0; s < 4; s++)
		out->d3d9_stream[s] = 0xFF;
	while (n < 32)
	{
		const DWORD token = *decl;
		const DWORD kind = (token & D3DVSD_TOKENTYPEMASK) >> D3DVSD_TOKENTYPESHIFT;
		if (token == D3DVSD_END())
			break;
		if (kind == D3DVSD_TOKEN_STREAM)
		{
			stream = static_cast<WORD>((token & D3DVSD_STREAMNUMBERMASK) >> D3DVSD_STREAMNUMBERSHIFT);
			offset = 0;
		}
		else if (kind == D3DVSD_TOKEN_STREAMDATA && !(token & 0x10000000u))
		{
			const DWORD type = (token & D3DVSD_DATATYPEMASK) >> D3DVSD_DATATYPESHIFT;
			const DWORD address = (token & D3DVSD_VERTEXREGMASK) >> D3DVSD_VERTEXREGSHIFT;
			if (type >= sizeof types / sizeof types[0] || address >= sizeof usages / sizeof usages[0])
				return false;
			out->elems[n].Stream = stream;
			out->elems[n].Offset = offset;
			out->elems[n].Type = types[type][0];
			offset = static_cast<WORD>(offset + types[type][1]);
			out->elems[n].Method = D3DDECLMETHOD_DEFAULT;
			out->elems[n].Usage = usages[address][0];
			out->elems[n].UsageIndex = usages[address][1];
			// Register 4 is D3DVSDE_PSIZE. A D3DCOLOR stored there is read as
			// float4. A point-size declaration supplies only .x.
			if (out->elems[n].Usage == D3DDECLUSAGE_PSIZE &&
			    out->elems[n].Type == D3DDECLTYPE_D3DCOLOR)
			{
				bool used_color1 = false;
				for (UINT k = 0; k < n; k++)
				{
					if (out->elems[k].Usage == D3DDECLUSAGE_COLOR && out->elems[k].UsageIndex == 1)
						used_color1 = true;
				}
				if (!used_color1)
				{
					out->elems[n].Usage = D3DDECLUSAGE_COLOR;
					out->elems[n].UsageIndex = 1;
				}
			}
			// D3D9 requires COLOR elements to be D3DCOLOR, and a point-size
			// element has one component. Floats in those registers (the terrain
			// UVs are a FLOAT2 at register 5) still have to reach the shader
			// input. A texcoord semantic fetches every component. The dcl
			// destination register stays the D3D8 address the shader reads.
			{
				const BYTE usage = out->elems[n].Usage;
				const BYTE type = out->elems[n].Type;
				const bool color_float = usage == D3DDECLUSAGE_COLOR && type != D3DDECLTYPE_D3DCOLOR;
				const bool psize_wide = usage == D3DDECLUSAGE_PSIZE && type != D3DDECLTYPE_FLOAT1;
				if (color_float || psize_wide)
				{
					bool used_tc[8] = {};
					for (UINT k = 0; k < n; k++)
					{
						if (out->elems[k].Usage == D3DDECLUSAGE_TEXCOORD && out->elems[k].UsageIndex < 8)
							used_tc[out->elems[k].UsageIndex] = true;
					}
					for (BYTE ti = 0; ti < 8; ti++)
					{
						if (!used_tc[ti])
						{
							out->elems[n].Usage = D3DDECLUSAGE_TEXCOORD;
							out->elems[n].UsageIndex = ti;
							break;
						}
					}
				}
			}
			out->inputs[n] = address;
			n++;
		}
		else if (kind == D3DVSD_TOKEN_STREAMDATA && (token & 0x10000000u))
		{
			offset = static_cast<WORD>(offset + ((token & D3DVSD_SKIPCOUNTMASK) >> D3DVSD_SKIPCOUNTSHIFT) * sizeof(DWORD));
		}
		else if (kind == D3DVSD_TOKEN_TESSELLATOR && !(token & 0x10000000u))
		{
			const DWORD usage_in = (token & D3DVSD_VERTEXREGINMASK) >> D3DVSD_VERTEXREGINSHIFT;
			const DWORD address = token & 0xF;
			UINT r;
			if (usage_in >= sizeof usages / sizeof usages[0] || address >= sizeof usages / sizeof usages[0])
				return false;
			out->elems[n].Stream = stream;
			out->elems[n].Offset = offset;
			for (r = 0; r < n; r++)
			{
				if (out->elems[r].Usage == usages[usage_in][0] && out->elems[r].UsageIndex == usages[usage_in][1])
				{
					out->elems[n].Stream = out->elems[r].Stream;
					out->elems[n].Offset = out->elems[r].Offset;
					break;
				}
			}
			out->elems[n].Type = D3DDECLTYPE_FLOAT3;
			out->elems[n].Method = D3DDECLMETHOD_CROSSUV;
			out->elems[n].Usage = usages[address][0];
			out->elems[n].UsageIndex = usages[address][1];
			if (out->elems[n].Usage == D3DDECLUSAGE_BLENDINDICES)
				out->elems[n].Method = D3DDECLMETHOD_DEFAULT;
			out->inputs[n] = address;
			n++;
		}
		else if (kind == D3DVSD_TOKEN_TESSELLATOR && (token & 0x10000000u))
		{
			const DWORD address = token & 0xF;
			if (address >= sizeof usages / sizeof usages[0])
				return false;
			out->elems[n].Stream = 0;
			out->elems[n].Offset = 0;
			out->elems[n].Type = D3DDECLTYPE_UNUSED;
			out->elems[n].Method = D3DDECLMETHOD_UV;
			out->elems[n].Usage = usages[address][0];
			out->elems[n].UsageIndex = usages[address][1];
			if (out->elems[n].Usage == D3DDECLUSAGE_BLENDINDICES)
				out->elems[n].Method = D3DDECLMETHOD_DEFAULT;
			out->inputs[n] = address;
			n++;
		}
		else if (kind == D3DVSD_TOKEN_CONSTMEM)
		{
			const DWORD words = 4 * ((token & D3DVSD_CONSTCOUNTMASK) >> D3DVSD_CONSTCOUNTSHIFT);
			DWORD address = (token & D3DVSD_CONSTADDRESSMASK) >> D3DVSD_CONSTADDRESSSHIFT;
			DWORD index;
			for (index = 0; index < words && out->def_count < 32; index += 4, address++)
			{
				EdmwDecl::Def *def = &out->defs[out->def_count++];
				def->reg = address;
				def->bits[0] = decl[index + 1];
				def->bits[1] = decl[index + 2];
				def->bits[2] = decl[index + 3];
				def->bits[3] = decl[index + 4];
			}
			decl += words;
		}
		else
		{
			return false;
		}
		decl++;
	}
	const D3DVERTEXELEMENT9 end = D3DDECL_END();
	out->elems[n] = end;
	out->count = n;
	// A D3DCOLOR in the point-size register is linked as COLOR. If it is the
	// only color and it was given the specular index, move it to diffuse.
	// This runtime does not fetch a specular color when diffuse is absent,
	// which leaves the mesh diffuse at zero.
	{
		int slot0 = -1;
		int slot1 = -1;
		for (UINT e = 0; e < n; e++)
		{
			if (out->elems[e].Usage != D3DDECLUSAGE_COLOR)
				continue;
			if (out->elems[e].UsageIndex == 0)
				slot0 = static_cast<int>(e);
			else if (out->elems[e].UsageIndex == 1)
				slot1 = static_cast<int>(e);
		}
		if (slot0 < 0 && slot1 >= 0)
			out->elems[slot1].UsageIndex = 0;
	}
	// vs_2_0 rejects two inputs with the same usage and index. The menu
	// globe declaration has two texcoord1 slots, which dropped the shader.
	{
		bool seen_tc[8];
		bool seen_color[2];
		memset(seen_tc, 0, sizeof seen_tc);
		memset(seen_color, 0, sizeof seen_color);
		for (UINT e = 0; e < n; e++)
		{
			if (out->elems[e].Usage == D3DDECLUSAGE_TEXCOORD)
			{
				BYTE idx = out->elems[e].UsageIndex;
				if (idx >= 8 || seen_tc[idx])
				{
					BYTE free = 0;
					while (free < 8 && seen_tc[free])
						free++;
					if (free >= 8)
						return false;
					out->elems[e].UsageIndex = free;
					idx = free;
				}
				seen_tc[idx] = true;
			}
			else if (out->elems[e].Usage == D3DDECLUSAGE_COLOR)
			{
				BYTE idx = out->elems[e].UsageIndex;
				if (idx >= 2 || seen_color[idx])
				{
					BYTE free = seen_color[0] ? 1 : 0;
					if (free >= 2 || seen_color[free])
						return false;
					out->elems[e].UsageIndex = free;
					idx = free;
				}
				seen_color[idx] = true;
			}
		}
	}
	// Pack stream numbers so a declaration that reads stream 0 and stream 2
	// does not leave a hole. The draw path binds the original stream's buffer
	// onto the packed index.
	{
		BYTE packed[16];
		for (int s = 0; s < 16; s++)
			packed[s] = 0xFF;
		BYTE next = 0;
		for (UINT e = 0; e < n; e++)
		{
			const WORD src = out->elems[e].Stream;
			if (src >= 16)
				return false;
			if (packed[src] == 0xFF)
				packed[src] = next++;
			out->elems[e].Stream = packed[src];
		}
		for (int s = 0; s < 4; s++)
			out->d3d9_stream[s] = packed[s];
	}
	return true;
}

static bool translate_function(const DWORD *function, int pixel, std::vector<DWORD> &body)
{
	DWORD ver;
	const DWORD *p;
	unsigned minor;
	if (!function)
		return false;
	ver = *function;
	if (pixel)
	{
		if ((ver & 0xFFFF0000u) != 0xFFFF0000u)
			return false;
	}
	else if ((ver & 0xFFFF0000u) != 0xFFFE0000u)
	{
		return false;
	}
	minor = ver & 0xFFu;
	if (minor == 0)
		ver |= 1;
	if (pixel && (ver & 0xFFu) > 4)
		return false;
	if (!pixel && (ver & 0xFFu) > 1)
		return false;
	body.push_back(ver);
	p = function + 1;
	for (unsigned guard = 0; *p != 0x0000FFFFu && guard < 4096; guard++)
	{
		DWORD tok = *p;
		unsigned op = tok & 0xFFFFu;
		int np;
		if (op == D3DSIO_COMMENT)
		{
			unsigned n = (tok >> 16) & 0x7FFFu;
			body.push_back(tok);
			for (unsigned c = 0; c < n; c++)
				body.push_back(p[1 + c]);
			p += 1 + n;
			continue;
		}
		np = params_for(op, pixel, ver & 0xFFu);
		if (np < 0)
		{
			edmw_logf("shader bad_op %08X pixel=%d\r\n", tok, pixel);
			return false;
		}
		// ps_1_x keeps these bits clear. vs_2_0, which the vertex path promotes
		// into, requires the instruction length or CreateVertexShader fails.
		if (pixel)
			tok &= ~D3DSI_INSTLENGTH_MASK;
		else
			tok = (tok & ~D3DSI_INSTLENGTH_MASK) | (static_cast<DWORD>(np) << 24);
		if (!pixel && op >= D3DSIO_M4x4 && op <= D3DSIO_M3x2 && np >= 3 && same_reg(p[1], p[2]))
		{
			int temp = find_free_temp(function);
			if (temp >= 0)
			{
				DWORD mov_dst = 0x80000000u | D3DSP_WRITEMASK_ALL | (D3DSPR_TEMP << D3DSP_REGTYPE_SHIFT) | (DWORD)temp;
				DWORD new_src = 0x80000000u | D3DSP_NOSWIZZLE | (D3DSPR_TEMP << D3DSP_REGTYPE_SHIFT) | (DWORD)temp;
				body.push_back(D3DSIO_MOV | (2u << 24));
				body.push_back(mov_dst);
				body.push_back(p[2]);
				body.push_back(tok);
				body.push_back(matrix_dest(op, p[1]));
				body.push_back(new_src);
				for (int i = 3; i <= np; i++)
					body.push_back(p[i]);
				p += 1 + np;
				continue;
			}
		}
		body.push_back(tok);
		for (int i = 1; i <= np; i++)
		{
			DWORD parm = p[i];
			if (i == 1 && !pixel && op != D3DSIO_DCL && op != D3DSIO_DEF && (parm & 0x80000000u))
			{
				parm = matrix_dest(op, parm);
				if (reg_type(parm) == D3DSPR_RASTOUT &&
				    (reg_num(parm) == D3DSRO_FOG || reg_num(parm) == D3DSRO_POINT_SIZE))
					parm = (parm & ~D3DSP_WRITEMASK_ALL) | D3DSP_WRITEMASK_ALL;
			}
			if (i > 1 && !pixel && op != D3DSIO_DEF && (p[1] & 0x80000000u) &&
			    reg_type(p[1]) == D3DSPR_RASTOUT &&
			    (reg_num(p[1]) == D3DSRO_FOG || reg_num(p[1]) == D3DSRO_POINT_SIZE) &&
			    (parm & 0x80000000u) && (parm & D3DSP_SWIZZLE_MASK) == D3DSP_NOSWIZZLE)
			{
				parm &= ~D3DSP_SWIZZLE_MASK;
			}
			body.push_back(parm);
		}
		p += 1 + np;
	}
	body.push_back(0x0000FFFFu);
	return true;
}

// vs_1_1 feeds a usage from its fixed register: diffuse is v5, specular v6,
// texcoord0 is v7. A color sitting on the point-size register (v4) arrives
// as zero. Retarget the declaration's registers onto those fixed slots.
static int edmw_legacy_vreg(BYTE usage, BYTE index)
{
	switch (usage)
	{
	case D3DDECLUSAGE_POSITION:
		return index == 0 ? 0 : -1;
	case D3DDECLUSAGE_BLENDWEIGHT:
		return index == 0 ? 1 : -1;
	case D3DDECLUSAGE_BLENDINDICES:
		return index == 0 ? 2 : -1;
	case D3DDECLUSAGE_NORMAL:
		return index == 0 ? 3 : -1;
	case D3DDECLUSAGE_PSIZE:
		return index == 0 ? 4 : -1;
	case D3DDECLUSAGE_COLOR:
		return index < 2 ? 5 + index : -1;
	case D3DDECLUSAGE_TEXCOORD:
		return index < 8 ? 7 + index : -1;
	default:
		return -1;
	}
}

static DWORD edmw_map_vreg(DWORD tok, const BYTE *remap)
{
	if ((tok & 0x80000000u) == 0 || reg_type(tok) != D3DSPR_INPUT)
		return tok;
	unsigned n = reg_num(tok);
	if (n >= 16)
		return tok;
	return (tok & ~D3DSP_REGNUM_MASK) | remap[n];
}

static void edmw_remap_shader_inputs(std::vector<DWORD> &body, const BYTE *remap)
{
	size_t i = 1;
	while (i < body.size())
	{
		DWORD tok = body[i];
		unsigned op = tok & 0xFFFFu;
		if (tok == 0x0000FFFFu)
			break;
		if (op == D3DSIO_COMMENT)
		{
			i += 1u + ((tok >> 16) & 0x7FFFu);
			continue;
		}
		int np = params_for(op, 0, body[0] & 0xFFu);
		if (np < 0 || i + 1u + static_cast<unsigned>(np) > body.size())
			break;
		if (op != D3DSIO_DEF)
		{
			for (int p = 1; p <= np; p++)
				body[i + static_cast<size_t>(p)] = edmw_map_vreg(body[i + static_cast<size_t>(p)], remap);
		}
		i += 1u + static_cast<unsigned>(np);
	}
}


bool edmw_translate_vs(const EdmwDecl *decl, const DWORD *function, std::vector<DWORD> &out)
{
	std::vector<DWORD> body;
	UINT i;
	out.clear();
	if (!decl || !function)
		return false;
	if (!translate_function(function, 0, body) || body.empty())
		return false;
	if (edmw_fow_vis_fog(body) > 0)
	{
		static int logs = 0;
		if (logs < 8)
		{
			logs++;
			edmw_log_always("fow ofog=v2\r\n");
		}
	}

	BYTE remap[16];
	int target[32];
	bool seen[16];
	bool collide = decl->count > 32;
	memset(seen, 0, sizeof seen);
	for (i = 0; i < 16; i++)
		remap[i] = static_cast<BYTE>(i);
	for (i = 0; i < decl->count && !collide; i++)
	{
		const int leg = edmw_legacy_vreg(decl->elems[i].Usage, decl->elems[i].UsageIndex);
		target[i] = leg >= 0 ? leg : static_cast<int>(decl->inputs[i]);
		if (decl->inputs[i] >= 16 || target[i] < 0 || target[i] >= 16 || seen[target[i]])
			collide = true;
		else
			seen[target[i]] = true;
	}
	int changed = 0;
	if (!collide)
	{
		int assigned[16];
		for (i = 0; i < 16; i++)
			assigned[i] = -1;
		for (i = 0; i < decl->count; i++)
		{
			const unsigned src = decl->inputs[i];
			if (assigned[src] >= 0 && assigned[src] != target[i])
				collide = true;
			assigned[src] = target[i];
		}
	}
	if (collide)
	{
		for (i = 0; i < 16; i++)
			remap[i] = static_cast<BYTE>(i);
	}
	else
	{
		for (i = 0; i < decl->count; i++)
		{
			const unsigned src = decl->inputs[i];
			if (remap[src] != static_cast<BYTE>(target[i]))
				changed = 1;
			remap[src] = static_cast<BYTE>(target[i]);
		}
	}
	if (changed)
	{
		static int logs = 0;
		if (logs < 4)
		{
			char line[240];
			int pos = wsprintfA(line, "shader inreg");
			for (i = 0; i < decl->count && pos < 180; i++)
			{
				const unsigned src = decl->inputs[i];
				if (src < 16 && remap[src] != src)
					pos += wsprintfA(line + pos, " %u->%u", src, remap[src]);
			}
			edmw_logf("%s\r\n", line);
			logs++;
		}
		edmw_remap_shader_inputs(body, remap);
	}

	// This driver rejects vs_1_1 outright. Promote it to vs_2_0 and declare
	// each input. vs_2_0 still accepts the old oPos write, which the globe uses.
	if ((body[0] & 0xFFFFu) < 0x0200u)
		body[0] = (body[0] & 0xFFFF0000u) | 0x0200u;
	out.push_back(body[0]);
	for (i = 0; i < decl->count; i++)
	{
		const unsigned src = decl->inputs[i];
		const DWORD vreg = (src < 16) ? remap[src] : src;
		DWORD usage = 0x80000000u | (decl->elems[i].UsageIndex << D3DSP_DCL_USAGEINDEX_SHIFT) | decl->elems[i].Usage;
		DWORD dest = 0x900F0000u | vreg;
		out.push_back(D3DSIO_DCL | (2u << 24));
		out.push_back(usage);
		out.push_back(dest);
	}
	for (i = 0; i < decl->def_count; i++)
	{
		const EdmwDecl::Def *def = &decl->defs[i];
		out.push_back(D3DSIO_DEF | (5u << 24));
		out.push_back(0xA00F0000u | def->reg);
		out.push_back(def->bits[0]);
		out.push_back(def->bits[1]);
		out.push_back(def->bits[2]);
		out.push_back(def->bits[3]);
	}
	for (i = 1; i < body.size(); i++)
		out.push_back(body[i]);
	// vs_2_0 has no mov into the address register, and it rejects a matrix
	// multiply from c[a0.x]. The menu globe's vs_1_1 does both.
	if ((out[0] & 0xFFFFu) >= 0x0200u)
	{
		for (size_t at = 1; at < out.size();)
		{
			DWORD tok = out[at];
			unsigned op = tok & 0xFFFFu;
			if (tok == 0x0000FFFFu)
				break;
			if (op == D3DSIO_COMMENT)
			{
				at += 1u + ((tok >> 16) & 0x7FFFu);
				continue;
			}
			int np = params_for(op, 0, 1);
			if (np < 0 || at + 1u + static_cast<unsigned>(np) > out.size())
				break;
			if (op == D3DSIO_MOV && np >= 1 && (out[at + 1] & 0x80000000u) && reg_type(out[at + 1]) == D3DSPR_ADDR)
				out[at] = (tok & ~0xFFFFu) | D3DSIO_MOVA;
			if (op >= D3DSIO_M4x4 && op <= D3DSIO_M3x2)
			{
				for (int p = 2; p <= np; p++)
					out[at + static_cast<size_t>(p)] &= ~D3DSHADER_ADDRESSMODE_MASK;
			}
			at += 1u + static_cast<unsigned>(np);
		}
	}
	fix_opos(out);
	return true;
}

bool edmw_translate_ps(const DWORD *function, std::vector<DWORD> &out)
{
	out.clear();
	return translate_function(function, 1, out);
}
