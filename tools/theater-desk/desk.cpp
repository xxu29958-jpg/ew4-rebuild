#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define UNICODE
#define _UNICODE
#include "session.hpp"

#ifndef EW4_DESK_ENGINE
#define EW4_DESK_ENGINE L"local"
#endif
#include "rules/decision_observer.hpp"
#include <windows.h>
#include <windowsx.h>
#include <memory>

namespace {
using namespace theater_desk;
using std::to_wstring;
using Text = std::wstring;

constexpr auto ink = RGB(232,236,223), gold = RGB(244,204,121), ash = RGB(146,172,173);
constexpr auto friendly = RGB(126,226,199), hostile = RGB(255,159,135);
constexpr int panel = 296;
std::unique_ptr<Session> view;

// Optional receipt for the actual window process. No order, map, target,
// contact or score leaves the planner. The observer never initiates a turn.
std::ofstream receipt;
void record_activation(int seat, std::string_view event, std::int64_t) {
    if (!CandidateDecision::active(seat) || seat < 0 || seat >= 256) return;
    const unsigned bit = event == "u_considered" ? 1U : event == "g_field" ? 2U : 0U;
    static std::array<std::array<unsigned, 256>, 2> seen{};
    auto& flags = seen[view->fast ? 1 : 0][seat];
    if (!bit || (flags & bit)) return;
    flags |= bit;
    receipt << "mode=" << (view->fast ? "fast" : "normal") << " seat=" << seat
            << " mask=" << view->defs.ai_ablation.operator_trial.effective(seat)
            << " event=" << event << '\n';
}
int file_id = 1, side, height, scale = 92;
bool halted = false;
HFONT small, regular, title;
std::array<RECT, 8> buttons{};
std::vector<std::pair<int,POINT>> hits;
int ticks = 0;
Text number(int n) { return to_wstring(n); }
Text name(int country) {
    const auto it = view->game.position.countries.find(country);
    if (it == view->game.position.countries.end()) return L"—";
    const auto& key = it->second.name;
    Text s(key.begin(),key.end());
    for (auto& ch : s) if (ch >= L'a' && ch <= L'z') ch -= 32;
    return s;
}
void box(HDC dc, RECT r, COLORREF bg) {
    SetDCBrushColor(dc,bg);
    FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void line(HDC dc, int x, int y, const Text& s, COLORREF color, HFONT font, bool center=false) {
    SelectObject(dc,font);
    SetTextAlign(dc,TA_TOP | (center ? TA_CENTER : TA_LEFT));
    SetTextColor(dc,color);
    TextOutW(dc,x,y,s.data(),static_cast<int>(s.size()));
}
void button(HDC dc, int index, int x, int y, int w, const Text& label, bool active) {
    auto& r=buttons.at(index);
    r={x,y,x+w,y+38};
    box(dc,r,active ? gold : RGB(51,75,84));
    line(dc,x+w/2,y+7,label,active ? RGB(21,36,42) : ink,regular,true);
}
void grid(HDC dc,int top,int bottom) {
    auto& v=*view;
    const auto& b=v.game.position;
    const auto& g=b.grid;
    const int row=v.focus/g.width, col=v.focus%g.width;
    const int reach=side/scale/2+2, dy=scale*54/64, h=dy*2/3, w=scale/2;
    const int rows=(bottom-top)/dy/2+2;
    auto old=SaveDC(dc);
    IntersectClipRect(dc,0,top,side,bottom);
    hits.clear();
    SelectObject(dc,GetStockObject(DC_BRUSH));
    SelectObject(dc,GetStockObject(DC_PEN));
    for(int y=std::max(0,row-rows);y<=std::min(g.height-1,row+rows);++y) {
        for(int dx=-reach;dx<=reach;++dx) {
            int x=col+dx;
            if(g.wrap_east_west) x=(x+g.width)%g.width;
            if(x<0 || x>=g.width) continue;
            const int i=y*g.width+x;
            const auto& c=b.tiles.at(i);
            if(!c.active) continue;
            int a=side/2+dx*scale+((y%2)-(row%2))*w;
            int q=(top+bottom)/2+(y-row)*dy;
            const bool seen=v.visible.at(i)!=0, sel=seen && i==v.selected;
            const bool move=seen && contains(v.moves,i), atk=seen && contains(v.targets,i);
            const bool own=seen && c.country==v.seat;
            const bool foe=seen && c.country && countries_hostile(b,v.seat,*c.country);
            const auto base = !seen ? RGB(27,42,53) : c.terrain_id==1 ? RGB(30,67,99) :
                              own ? RGB(40,79,72) : foe ? RGB(90,60,59) : RGB(62,77,75);
            auto verts=[&](int r,COLORREF fill) {
                POINT p[]={{a,q-h+r},{a+w-r,q-h/2+r/2},{a+w-r,q+h/2-r/2},
                           {a,q+h-r},{a-w+r,q+h/2-r/2},{a-w+r,q-h/2+r/2}};
                SetDCPenColor(dc,fill);
                SetDCBrushColor(dc,fill);
                Polygon(dc,p,6);
            };
            if(sel || atk || move) verts(1,sel ? gold : atk ? hostile : friendly);
            verts(sel || atk || move ? 4 : 1,base);
            if(!seen) continue;
            hits.emplace_back(i,POINT{a,q});
            const bool city=c.construction && c.construction->type==0;
            line(dc,a,q-32,(city ? L"◆ " : L"")+number(i),city ? gold : ash,small,true);
            if(c.unit) {
                const int who=c.force_country().value_or(-1);
                const auto tint=who==v.seat ? friendly : countries_hostile(b,v.seat,who) ? hostile : ink;
                const auto role=v.defs.armies.at(c.unit->definition_index).category;
                const wchar_t* kind=role==ArmyCategory::infantry ? L"步" : role==ArmyCategory::artillery ? L"炮" :
                    role==ArmyCategory::cavalry ? L"骑" : role==ArmyCategory::navy ? L"舰" : L"垒";
                line(dc,a,q-13,name(who)+L" "+kind,tint,regular,true);
                line(dc,a,q+10,number(c.unit->strength),ink,regular,true);
            } else {
                line(dc,a,q-8,move ? L"可达" : c.country ? name(*c.country) : L"·",move ? friendly : ash,regular,true);
            }
        }
    }
    RestoreDC(dc,old);
}
void paint(HDC dc, RECT area) {
    auto& v=*view;
    const auto& game=v.game;
    const auto& b=game.position;
    const auto& n=b.countries.at(v.seat);
    const auto& funds=n.resources;
    const auto i=n.sector_budgets.find(b.player_sector);
    const auto local=i!=n.sector_budgets.end()?i->second:ResourceAmounts{};
    side=area.right-panel;
    height=area.bottom;
    SetBkMode(dc,TRANSPARENT);
    box(dc,area,RGB(13,26,35));
    box(dc,{side,0,area.right,height},RGB(24,43,53));
    line(dc,22,18,L"1805    /    多瑙河战区",gold,title);
    line(dc,side-230,24,L"第 "+number(game.battle.round)+L" 回合     "+name(game.turn.current_country),ink,regular);
    if(v.human() || game.battle.player_won) grid(dc,65,height-64);
    else {
        hits.clear();
        line(dc,side/2,height/2-45,L"各国正在行动",ink,title,true);
        line(dc,side/2,height/2,L"第 "+number(game.battle.round)+L" 回合     "+name(game.turn.current_country)+
             L"    ·    "+number(ticks)+L" 步",ash,regular,true);
    }
    line(dc,20,height-55,L"左键选中或下令     右键查看     方向键平移     Tab 切换部队",ink,regular);
    line(dc,20,height-26,L"青框  移动       红框  攻击       ◆ 城市       数字为地块号与当前兵力",ash,small);
    const int left=side+20;
    line(dc,left,19,L"奥地利  /  战区 "+number(b.player_sector),ink,title);
    line(dc,left,64,L"国库   "+number(funds.money)+L"    工业   "+number(funds.industry),ink,regular);
    line(dc,left,92,L"粮食   "+number(funds.food),ink,regular);
    line(dc,left,129,L"本区    "+number(local.money)+L" 钱    "+number(local.industry)+L" 工",friendly,regular);
    Text support=n.support_sector<0 ? L"本轮暂未分配支援" :
        L"支援 → 区 "+number(n.support_sector)+L"   "+number(n.support_grant.money)+L" 钱  "+
        number(n.support_grant.industry)+L" 工";
    line(dc,left,159,support,ash,regular);
    box(dc,{left,200,area.right-20,201},RGB(66,89,94));
    const int tile=v.selected;
    if((v.human() || game.battle.player_won) && tile>=0 && v.visible.at(tile)) {
        const auto& cell=b.tiles.at(tile);
        line(dc,left,218,L"地块 "+number(tile)+L"    "+(cell.country?name(*cell.country):L"—"),gold,regular);
        if(cell.unit) {
            const auto& u=*cell.unit;
            line(dc,left,247,L"兵力 "+number(u.strength)+L" / "+number(u.maximum_strength)+
                 L"     移动 "+number(u.movement),ink,regular);
            if(cell.force_country()==v.seat) {
                line(dc,left,276,L"孤立 "+number(u.turns_isolated)+L" 轮     上次补给 "+
                     (u.supply_cost<0?Text(L"—"):number(u.supply_cost)),ink,regular);
                line(dc,left,305,commands_unit(b,v.seat,tile)?L"本区部队":L"其他战区指挥",friendly,regular);
            } else line(dc,left,276,L"驻军   "+name(cell.force_country().value_or(-1)),ash,regular);
        } else line(dc,left,247,L"当前无驻军",ash,regular);
    }
    const int y=height-212;
    const Text status=halted?L"已暂停，请重新读取存档":game.battle.player_won ?
        (*game.battle.player_won ? L"战局结束 · 胜利" : L"战局结束 · 失利") : v.message;
    line(dc,left,y-38,status,gold,regular);
    button(dc,0,left,y,256,v.human()?L"结束回合":game.battle.player_won?L"已结束":L"正在调度",v.human() && !halted);
    button(dc,1,left,y+48,121,v.fast ? L"速度 · 快进" : L"速度 · 普通",false);
    button(dc,2,left+131,y+48,125,L"保存",false);
    for(int k=1;k<=3;++k)
        button(dc,k+2,left+(k-1)*87,y+100,81,L"档 "+number(k),k==file_id);
    line(dc,left,height-57,L"各档独立   ·   每次下令自动保存",ash,small);
    line(dc,left,height-31,L"增强 AI    /    G + U    /    96 节点",ash,small);
}

void open_slot(int index) {
    view->open(view->root / "progress" / ("slot-"+std::to_string(index)));
    file_id=index;
    halted=false;
    ticks=0;
}
void input(POINT cursor, bool inspect) {
    if(cursor.x>=side) {
        if(inspect) return;
        for(int i=0;i<6;++i) if(PtInRect(&buttons[i],cursor)) {
            if(i>=3 && (halted || view->human() || view->game.battle.player_won)) open_slot(i-2);
            else if(i==1) view->fast=!view->fast;
            else if(i==2 && !halted) {
                view->save(view->game);
                view->message=L"保存完成";
            } else if(i==0 && !halted) {ticks=0;view->end_turn();}
            return;
        }
        return;
    }
    if(halted || !view->human() || cursor.y<65 || cursor.y>=height-64) return;
    int best=-1, distance=scale*scale;
    for(auto& [id,p]:hits) {
        const int x=std::abs(p.x-cursor.x),y=std::abs(p.y-cursor.y);
        if(x>=scale/2 || y*2*scale+x*(scale*54/64*2/3)*2>2*scale*(scale*54/64*2/3)) continue;
        const int delta=x*x+y*y;
        if(delta<distance){distance=delta;best=id;}
    }
    if(best>=0)view->click(best,inspect);
}
void navigate(WPARAM key) {
    auto& v=*view;
    if(!v.human() || halted) return;
    const auto& b=v.game.position;
    if(key==VK_TAB) {
        for(int i=1;i<=b.grid.tile_count();++i) {
            int tile=(v.selected+i)%b.grid.tile_count();
            if(v.visible[tile] && commands_unit(b,v.seat,tile) && has_available_action(b,tile)) {
                v.focus=tile;
                v.click(tile,true);
                break;
            }
        }
    } else if(key==VK_HOME) v.focus=v.selected;
    else {
        int x=v.focus%b.grid.width+(key==VK_RIGHT)-(key==VK_LEFT);
        int y=v.focus/b.grid.width+(key==VK_DOWN)-(key==VK_UP);
        if(b.grid.wrap_east_west) x=(x+b.grid.width)%b.grid.width;
        v.focus=std::clamp(y,0,b.grid.height-1)*b.grid.width+std::clamp(x,0,b.grid.width-1);
    }
}
LRESULT CALLBACK proc(HWND win,UINT msg,WPARAM wp,LPARAM lp) try {
    switch(msg) {
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={940,690};
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINT:
    case WM_PRINTCLIENT: {
        RECT r{};
        GetClientRect(win,&r);
        const auto dc=reinterpret_cast<HDC>(wp);
        const int level=SaveDC(dc);
        paint(dc,r);
        RestoreDC(dc,level);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target=BeginPaint(win,&ps);
        RECT r{};
        GetClientRect(win,&r);
        auto dc=CreateCompatibleDC(target);
        auto back=CreateCompatibleBitmap(target,r.right,r.bottom);
        auto previous=SelectObject(dc,back);
        paint(dc,r);
        BitBlt(target,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);
        SelectObject(dc,previous);
        DeleteObject(back);
        DeleteDC(dc);
        EndPaint(win,&ps);
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN:
        input({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},msg==WM_RBUTTONDOWN);
        InvalidateRect(win,nullptr,FALSE);
        return 0;
    case WM_KEYDOWN:
        navigate(wp);
        InvalidateRect(win,nullptr,FALSE);
        return 0;
    case WM_TIMER:
        if(!halted && !view->human() && !view->game.battle.player_won) {
            const auto start=GetTickCount64();
            do {
                view->step();
                if(++ticks>200000) throw std::runtime_error("Turn did not return to the player");
            } while (!view->human() && !view->game.battle.player_won && GetTickCount64()-start<24);
            InvalidateRect(win,nullptr,FALSE);
        }
        return 0;
    case WM_CLOSE:
        if(!halted) view->save(view->game);
        DestroyWindow(win);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(win,msg,wp,lp);
} catch(const std::exception& ex) {
    halted=true;
    MessageBoxA(win,ex.what(),"1805 / action suspended",MB_ICONWARNING);
    InvalidateRect(win,nullptr,FALSE);
    return 0;
}
HFONT font(int size,int weight) {
    return CreateFontW(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
}
} // namespace

int APIENTRY wWinMain(HINSTANCE app,HINSTANCE,LPWSTR,int how) try {
    wchar_t path[32768]{};
    auto count=GetModuleFileNameW(nullptr,path,32768);
    if(!count || count>=32768) throw std::runtime_error("Missing executable path");
    view=std::make_unique<Session>(fs::path(path).parent_path());
    open_slot(1);
    wchar_t audit[2]{};
    if (GetEnvironmentVariableW(L"EW4_DESK_RECEIPT", audit, 2) == 1 && audit[0] == L'1' && !operator_counter) {
        receipt.open(view->root / "progress" / "activation.log", std::ios::app);
        if (receipt) operator_counter = record_activation;
    }
    small=font(14,400);
    regular=font(17,500);
    title=font(23,700);
    WNDCLASSW wc{};
    wc.lpfnWndProc=proc;
    wc.hInstance=app;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.lpszClassName=L"EW4TheaterDesk";
    if(!RegisterClassW(&wc)) throw std::runtime_error("Window class unavailable");
    const auto win=CreateWindowW(wc.lpszClassName,L"1805  ·  乌尔姆战区推演    /    " EW4_DESK_ENGINE,
        WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,1180,770,nullptr,nullptr,app,nullptr);
    if(!win || !SetTimer(win,1,16,nullptr))throw std::runtime_error("Window unavailable");
    ShowWindow(win,how);
    MSG event{};
    while(GetMessageW(&event,nullptr,0,0)>0) {
        TranslateMessage(&event);
        DispatchMessageW(&event);
    }
    DeleteObject(small);
    DeleteObject(regular);
    DeleteObject(title);
    return 0;
} catch(const std::exception& e) {
    MessageBoxA(nullptr,e.what(),"1805 / startup",MB_ICONERROR);
    return 1;
}
