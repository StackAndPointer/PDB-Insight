#pragma once

#include "PDBViewerGlobals.h"

void ExportToCSV(HWND hWnd);
void ExportToXML(HWND hWnd);
void ExportToJson(HWND hWnd);
void ExportAbiDiff(HWND hWnd);
void ExportToIdl(HWND hWnd);
void ExportToRust(HWND hWnd);
void ExportToCSharp(HWND hWnd);
void ExportTemplate(HWND hWnd);
void ExportFunctionsToCSV(HWND hWnd);
void ExportClassesToCSV(HWND hWnd);
enum class HeaderMode { Direct, Compilable, C };
void ExportHeader(HWND hWnd, HeaderMode mode);
void ExportAllHeaders(HWND hWnd, HeaderMode mode);
void ExportFullHeader(HWND hWnd, HeaderMode mode);
void ExportEnumsHeader(HWND hWnd);
void PreviewExport(HWND hWnd, int format);
