// SPDX-License-Identifier: MIT
#pragma once
// Non-Windows build: Microsoft's source annotations (SAL) as empty macros.
// DirectXMath (third_party/DirectXMath) and the DirectX SDK headers use them;
// they only matter for MSVC's /analyze.
#define _In_
#define _In_opt_
#define _In_z_
#define _In_reads_(n)
#define _In_reads_opt_(n)
#define _In_reads_bytes_(n)
#define _In_reads_bytes_opt_(n)
#define _Out_
#define _Out_opt_
#define _Out_writes_(n)
#define _Out_writes_opt_(n)
#define _Out_writes_bytes_(n)
#define _Out_writes_bytes_opt_(n)
#define _Out_writes_all_(n)
#define _Inout_
#define _Inout_opt_
#define _Inout_updates_(n)
#define _Inout_updates_bytes_(n)
#define _Outptr_
#define _Outptr_opt_
#define _COM_Outptr_
#define _COM_Outptr_opt_
#define _Ret_maybenull_
#define _Ret_notnull_
#define _Check_return_
#define _Must_inspect_result_
#define _Success_(x)
#define _Analysis_assume_(x)
#define _Use_decl_annotations_
#define _Field_size_(n)
#define _Field_size_bytes_(n)
#define _Printf_format_string_
#define _Null_terminated_
#define _Pre_
#define _Post_
#define _Deref_out_
