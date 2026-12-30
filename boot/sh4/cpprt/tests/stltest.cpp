/*
 * PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Checks of the STL (STLport) of the user-mode modules
 * COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
 */

/*
 * stltest.exe, in the console: the containers, the algorithms, the
 * strings (wchar_t is 2 bytes), the exceptions of the library, the
 * string streams, std::cout and a file stream. Each check prints PASS or
 * FAIL, then the counts.
 */

#include <algorithm>
#include <bitset>
#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <windef.h>
#include <winbase.h>

static int Passed, Failed;

static void Check(const char *Name, bool Ok)
{
    printf("%s  %s\n", Ok ? "PASS" : "FAIL", Name);
    if (Ok)
        Passed++;
    else
        Failed++;
}

struct IsOdd : public std::unary_function<int, bool>
{
    bool operator()(int Value) const { return (Value & 1) != 0; }
};

int main()
{
    printf("The STL (STLport) on the SH-4 (stltest)\n\n");

    {
        std::vector<int> V;
        for (int i = 0; i < 1000; i++)
            V.push_back((i * 7919) % 1000);
        std::sort(V.begin(), V.end());
        bool Ok = V.size() == 1000 && V.front() == 0 && V.back() == 999;
        for (size_t i = 1; Ok && i < V.size(); i++)
            Ok = V[i - 1] <= V[i];
        Check("vector: push_back 1000, sort", Ok);
    }
    {
        std::string S = "Dream";
        S += "cast";
        S.insert(0, "Sega ");
        bool Ok = S == "Sega Dreamcast" && S.find("cast") == 10 && S.substr(5, 5) == "Dream"
                  && S.rfind('a') == 11 && S.size() == 14;
        Check("string: append, insert, find, substr", Ok);
    }
    {
        std::wstring W = L"ReactOS";
        W += L" SH-4";
        bool Ok = sizeof(wchar_t) == 2 && W.size() == 12 && W[7] == L' ' && W.find(L"SH") == 8
                  && wcscmp(W.c_str(), L"ReactOS SH-4") == 0;
        Check("wstring: 2-byte wchar_t, the Win32 strings", Ok);
    }
    {
        std::map<std::string, int> M;
        M["three"] = 3;
        M["one"] = 1;
        M["two"] = 2;
        std::string Order;
        for (std::map<std::string, int>::const_iterator It = M.begin(); It != M.end(); ++It)
            Order += It->first + ",";
        bool Ok = M.size() == 3 && M["two"] == 2 && M.find("four") == M.end()
                  && Order == "one,three,two,";
        Check("map: insert, find, ordered iteration", Ok);
    }
    {
        std::set<int> S;
        for (int i = 0; i < 100; i++)
            S.insert(i % 10);
        std::list<int> L(S.begin(), S.end());
        L.reverse();
        std::deque<int> D;
        D.push_back(1);
        D.push_front(0);
        D.push_back(2);
        Check("set, list (reverse), deque (push_front)",
              S.size() == 10 && L.front() == 9 && L.back() == 0 && D[0] == 0 && D[2] == 2);
    }
    {
        std::vector<int> V(10);
        for (int i = 0; i < 10; i++)
            V[i] = i;
        int Sum = std::accumulate(V.begin(), V.end(), 0);
        int Odd = (int)std::count_if(V.begin(), V.end(), IsOdd());
        std::reverse(V.begin(), V.end());
        std::vector<int>::iterator Found = std::find(V.begin(), V.end(), 3);
        Check("algorithms: accumulate, count_if, reverse, find",
              Sum == 45 && Odd == 5 && V[0] == 9 && Found - V.begin() == 6);
    }
    {
        bool Ok = false;
        std::vector<int> V(3);
        try { V.at(5) = 1; } catch (const std::out_of_range &) { Ok = true; }
        bool Ok2 = false;
        std::string S = "abc";
        try { S.at(10); } catch (const std::exception &Error) { Ok2 = Error.what() != NULL; }
        Check("vector::at and string::at throw std::out_of_range", Ok && Ok2);
    }
    {
        bool Ok = false;
        try { throw std::runtime_error("disk full"); }
        catch (const std::exception &Error) { Ok = std::string(Error.what()) == "disk full"; }
        Check("std::runtime_error, what()", Ok);
    }
    {
        std::ostringstream Out;
        Out << "x=" << 42 << " y=" << 2.5 << " " << std::hex << 255;
        std::istringstream In("17 3.25 word");
        int I = 0;
        double D = 0;
        std::string W;
        In >> I >> D >> W;
        Check("stringstream: write and read numbers", Out.str() == "x=42 y=2.5 ff" && I == 17
              && D == 3.25 && W == "word");
    }
    {
        std::wostringstream Out;
        Out << L"n=" << 7;
        Check("wostringstream", Out.str() == L"n=7");
    }
    {
        std::bitset<16> B(0xA5);
        std::auto_ptr<std::string> P(new std::string("owned"));
        Check("bitset, auto_ptr", B.count() == 4 && B.test(0) && !B.test(1) && *P == "owned");
    }
    {
        char Path[MAX_PATH], Dir[MAX_PATH];
        GetTempPathA(sizeof(Dir), Dir);
        GetTempFileNameA(Dir, "stl", 0, Path);
        {
            std::ofstream Out(Path);
            Out << "line one\n" << 12345 << "\n";
        }
        std::ifstream In(Path);
        std::string Line;
        int Number = 0;
        std::getline(In, Line);
        In >> Number;
        bool Ok = In.good() && Line == "line one" && Number == 12345;
        In.close();
        DeleteFileA(Path);
        Check("ofstream and ifstream: a file in %TEMP%", Ok);
    }
    {
        std::cout << "      (std::cout writes this line)" << std::endl;
        Check("std::cout", std::cout.good());
    }
    {
        std::vector<int> V(20000);
        for (size_t i = 0; i < V.size(); i++)
            V[i] = rand();
        DWORD Start = GetTickCount();
        std::sort(V.begin(), V.end());
        DWORD Elapsed = GetTickCount() - Start;
        Check("sort of 20000 numbers", std::adjacent_find(V.begin(), V.end(),
                                                          std::greater<int>()) == V.end());
        printf("      %lu ms\n", Elapsed);
    }

    printf("\n%d passed, %d failed\n", Passed, Failed);
    return Failed ? 1 : 0;
}
