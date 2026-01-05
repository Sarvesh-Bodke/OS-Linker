#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <map>
#include <cctype>
#include <string>
#include <algorithm>
using namespace std;

struct Token {
    string value;
    int line;
    int offset;
};

string src;
size_t pos = 0;
int linenum = 1, lineoffset = 1;
int prevLine = 1, prevOffset = 0;
ifstream infile;

// error/warning counters
int Errors = 0;
int Warnings = 0;
vector<string> redefineWarnings;

// ========== Lexer ==========
int peekChar() {
    if (pos >= src.size()) return EOF;
    return (unsigned char)src[pos];
}

int getChar() {
    if (pos >= src.size()) return EOF;
    int c = (unsigned char)src[pos++];
    prevLine = linenum;
    prevOffset = lineoffset;
    if (c == '\n') { linenum++; lineoffset = 1; }
    else lineoffset++;
    return c;
}

Token getToken() {
    while (true) {
        int c = peekChar();
        if (c == EOF) return {"", linenum, lineoffset};
        if (isspace(c)) { getChar(); continue; }
        break;
    }
    int startLine = linenum, startOffset = lineoffset;
    int c = getChar();
    if (isdigit(c)) {
        string buf(1, (char)c);
        while (isdigit(peekChar())) buf.push_back((char)getChar());
        return {buf, startLine, startOffset};
    } else if (isalpha(c)) {
        string buf(1, (char)c);
        while (isalnum(peekChar())) buf.push_back((char)getChar());
        return {buf, startLine, startOffset};
    } else if (c == 'I' || c == 'A' || c == 'R' || c == 'E' || c == 'M') {
        string buf(1, (char)c);
        return {buf, startLine, startOffset};
    } else {
        return {"", startLine, startOffset};
    }
}

// ========== Error Handling ==========
void parseError(int code, const Token &t) {
    static const char* errstr[] = {
        "TOO_MANY_DEF_IN_MODULE",
        "TOO_MANY_USE_IN_MODULE",
        "TOO_MANY_INSTR",
        "NUM_EXPECTED",
        "SYM_EXPECTED",
        "MARIE_EXPECTED",
        "SYM_TOO_LONG"
    };
    int line = t.value.empty() ? prevLine : t.line;
    int off  = t.value.empty() ? prevOffset : t.offset;
    cout << "Syntax Error line " << line << " offset " << off << ": " << errstr[code] << endl;
    exit(1);
}

// ========== Readers ==========
int readInt() {
    Token t = getToken();
    if (t.value.empty()) parseError(3, t);
    for (char c : t.value) if (!isdigit(c)) parseError(3, t);
    return stoi(t.value);
}

string readSymbol() {
    Token t = getToken();
    if (t.value.empty()) parseError(4, t);
    if (!isalpha(t.value[0])) parseError(4, t);
    if (t.value.length() > 16) parseError(6, t);
    return t.value;
}

char readMARIE() {
    Token t = getToken();
    if (t.value.empty()) parseError(5, t);
    char c = t.value[0];
    if (c!='I' && c!='A' && c!='R' && c!='E' && c!='M') parseError(5, t);
    return c;
}

// ========== Symbol Table Structures ==========
struct Symbol {
    string name;
    int addr;
    int module;
    bool multiply = false;
    bool used = false;
};

vector<Symbol> symtab;
map<string,int> symIndex;
vector<int> moduleBase;
vector<int> moduleSize;

// ========== Pass 1 ==========
void Pass1() {
    int base = 0, moduleNum = 0;
    while (true) {
        Token t = getToken();
        if (t.value.empty()) break;
        int defcount = stoi(t.value);
        if (defcount > 16) parseError(0, t);

        vector<pair<string,int>> defs;
        for (int i=0;i<defcount;i++) {
            string sym = readSymbol();
            int rel = readInt();
            defs.push_back({sym, rel});
        }

        Token ut = getToken();
        if (ut.value.empty()) parseError(1, ut);
        int usecount = stoi(ut.value);
        if (usecount > 16) parseError(1, ut);
        for (int i=0;i<usecount;i++) readSymbol();

        Token it = getToken();
        if (it.value.empty()) parseError(2, it);
        int instcount = stoi(it.value);
        if (base + instcount > 512) parseError(2, it);
        for (int i=0;i<instcount;i++) {
            readMARIE();
            readInt();
        }

        // handle defs
        for (auto &p : defs) {
            string sym = p.first;
            int rel = p.second;
            int abs = base + rel;

            if (symIndex.count(sym)) {
                // Multiple def → only redefinition warning
                symtab[symIndex[sym]].multiply = true;
                redefineWarnings.push_back("Warning: Module " + to_string(moduleNum) +
                                           ": " + sym + " redefinition ignored");
                Errors++;
                Warnings++;
                continue; // skip further checks
            }

            if (rel >= instcount) {
                cout << "Warning: Module " << moduleNum << ": " << sym
                     << "=" << rel << " valid=[0.." << instcount-1
                     << "] assume zero relative" << endl;
                abs = base; // assume zero relative
                Warnings++;
            }

            Symbol s;
            s.name = sym;
            s.addr = abs;
            s.module = moduleNum;
            symIndex[sym] = symtab.size();
            symtab.push_back(s);
        }

        moduleBase.push_back(base);
        moduleSize.push_back(instcount);
        base += instcount;
        moduleNum++;
    }
}

// ========== Pass 2 ==========
string padding(int num, int w) {
    string s = to_string(num);
    while ((int)s.size() < w) s = "0" + s;
    return s;
}

void Pass2(const string &filename) {
    infile.close();
    infile.open(filename);
    src.clear();
    { string line; while(getline(infile,line)){ src+=line; src.push_back('\n'); } }
    pos=0; linenum=1; lineoffset=1; prevLine=1; prevOffset=0;

    int base=0, moduleNum=0;
    while (true) {
        Token t = getToken();
        if (t.value.empty()) break;
        int defcount = stoi(t.value);
        for(int i=0;i<defcount;i++){ readSymbol(); readInt(); }
        int usecount = readInt();
        vector<string> useList(usecount);
        vector<bool> used(usecount,false);
        for(int i=0;i<usecount;i++) useList[i]=readSymbol();
        int instcount = readInt();
        for(int i=0;i<instcount;i++) {
            char mode = readMARIE();
            int instr = readInt();
            int opcode = instr/1000, operand = instr%1000;
            int resolved = instr; string err="";

            if (opcode >= 10) {
                // Illegal opcode — same for any addressing mode
                cout<<padding(base+i,3)<<": "<<padding(9999,4)<<" Error: Illegal opcode; treated as 9999"<<endl;
                Errors++;
                continue;
            }

            if (mode=='A') {
                if (operand>=512) {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000,4)<<" Error: Absolute address exceeds machine size; zero used"<<endl;
                    Errors++;
                } else {
                    cout<<padding(base+i,3)<<": "<<padding(instr,4)<<endl;
                }
            }
            else if (mode=='R') {
                if (operand>=instcount) {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000+base,4)<<" Error: Relative address exceeds module size; relative zero used"<<endl;
                    Errors++;
                } else {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000+base+operand,4)<<endl;
                }
            }
            else if (mode=='I') {
                // Immediate mode: illegal immediate operand if operand >= 900
                if (operand >= 900) {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000+999,4)<<" Error: Illegal immediate operand; treated as 999"<<endl;
                    Errors++;
                } else {
                    cout<<padding(base+i,3)<<": "<<padding(instr,4)<<endl;
                }
            }
            else if (mode=='E') {
                if (operand>=usecount || usecount==0) {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000+base,4)<<" Error: External operand exceeds length of uselist; treated as relative=0"<<endl;
                    Errors++;
                } else {
                    used[operand]=true;
                    string sym = useList[operand];
                    if (symIndex.count(sym)) {
                        cout<<padding(base+i,3)<<": "<<padding(opcode*1000+symtab[symIndex[sym]].addr,4)<<endl;
                        symtab[symIndex[sym]].used = true;
                    } else {
                        cout<<padding(base+i,3)<<": "<<padding(opcode*1000,4)<<" Error: "<<sym<<" is not defined; zero used"<<endl;
                        Errors++;
                    }
                }
            }
            else if (mode=='M') {
                if (operand >= (int)moduleBase.size()) {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000,4)<<" Error: Illegal module operand ; treated as module=0"<<endl;
                    Errors++;
                } else {
                    cout<<padding(base+i,3)<<": "<<padding(opcode*1000+moduleBase[operand],4)<<endl;
                }
            }
        }
        for(int i=0;i<usecount;i++) if(!used[i]) {
            cout<<"Warning: Module "<<moduleNum<<": uselist["<<i<<"]="<<useList[i]<<" was not used"<<endl;
            Warnings++;
        }
        base+=instcount; moduleNum++;
    }
}

// ========== Main ==========
int main(int argc,char* argv[]) {
    if(argc<2){ cout<<"Usage: ./linker <inputfile>"<<endl; return 1; }
    infile.open(argv[1]); if(!infile){ cout<<"Cannot open input file."<<endl; return 1; }
    { string line; while(getline(infile,line)){ src+=line; src.push_back('\n'); } }
    pos=0; linenum=1; lineoffset=1; prevLine=1; prevOffset=0;

    Pass1();

    for (auto &w : redefineWarnings) cout<<w<<endl;

    cout<<"SymTable:"<<endl;
    for(auto &s: symtab) {
        cout<<s.name<<"="<<s.addr;
        if(s.multiply) cout<<" Error: This variable is multiple times defined; first value used";
        cout<<endl;
    }

    cout<<endl<<"BinaryCode:"<<endl;
    Pass2(argv[1]);

    cout << endl;

    for(auto &s: symtab) if(!s.used) {
        cout<<"Warning: Module "<<s.module<<": "<<s.name<<" was defined but never used"<<endl;
        Warnings++;
    }

    cout<<"\nSummary: Errors="<<Errors<<" Warnings="<<Warnings<<endl;
    return 0;
}

