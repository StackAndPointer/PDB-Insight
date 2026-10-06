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
void ExportHeader(HWND hWnd);
void ExportAllHeaders(HWND hWnd);
void ExportEnumsHeader(HWND hWnd);
void PreviewExport(HWND hWnd, int format);
