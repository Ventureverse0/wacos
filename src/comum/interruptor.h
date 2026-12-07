// Interruptor Liquid Glass (o botão liga/desliga do button.jpg): trilho escuro em pílula com um brilho
// laranja radial quando ligado (mais forte na borda esquerda do pino), o rótulo "ON" à esquerda e o pino
// de vidro fosco — mais alto que o trilho, com trama de pontos e um disco hachurado — e a borda de vidro.
// A mesma peça em todos os apps (Ajustes, Central de Controle, Relógio, Time Machine, Finder) e nos dois
// temas: o trilho continua escuro, só o estado ligado acende em laranja (antes era o azul de destaque e o
// verde do iOS). Só pincéis de degradê (Issue #304: as coleções de paradas ficam em cache por alvo de
// desenho, por thread, como no vidro::Borda) — funciona em qualquer ID2D1RenderTarget, inclusive o de DC.
#pragma once
#include <d2d1_1.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "vidro.h"

namespace interruptor {

// a cor de "ligado" em todo o sistema
inline D2D1_COLOR_F Laranja() { return D2D1::ColorF(1.0f, 0.50f, 0.06f, 1); }

namespace interno {

struct Cache {
    ID2D1RenderTarget* rt = nullptr;
    ID2D1GradientStopCollection* brilho = nullptr;  // laranja: centro aceso, borda transparente
    ID2D1GradientStopCollection* vidro = nullptr;   // branco: 0,32 na esquerda (o brilho aparece), 0,80 na direita
    ID2D1GradientStopCollection* luz = nullptr;     // branco: destaque do orbe, mais forte à esquerda acima
};
inline Cache& CacheDe() { thread_local Cache c; return c; }

// uma vez por alvo de desenho (por thread), igual ao vidro::Borda (Issue #304)
inline void Coleta(ID2D1RenderTarget* rt) {
    Cache& c = CacheDe();
    if (c.rt == rt) return;
    if (c.brilho) { c.brilho->Release(); c.brilho = nullptr; }
    if (c.vidro) { c.vidro->Release(); c.vidro = nullptr; }
    if (c.luz) { c.luz->Release(); c.luz = nullptr; }
    if (c.rt) c.rt->Release();
    c.rt = rt;
    rt->AddRef();
    D2D1_GRADIENT_STOP g[3] = { { 0,    D2D1::ColorF(1, 0.72f, 0.28f, 1.00f) },
                                { 0.35f, D2D1::ColorF(1, 0.52f, 0.10f, 0.90f) },
                                { 1,    D2D1::ColorF(1, 0.42f, 0.02f, 0.00f) } };
    rt->CreateGradientStopCollection(g, 3, &c.brilho);
    D2D1_GRADIENT_STOP v[2] = { { 0, D2D1::ColorF(1, 1, 1, 0.32f) }, { 1, D2D1::ColorF(1, 1, 1, 0.80f) } };
    rt->CreateGradientStopCollection(v, 2, &c.vidro);
    D2D1_GRADIENT_STOP l[2] = { { 0, D2D1::ColorF(1, 1, 1, 0.55f) }, { 1, D2D1::ColorF(1, 1, 1, 0.00f) } };
    rt->CreateGradientStopCollection(l, 2, &c.luz);
}

// o rótulo "ON": fonte própria por thread, na família do sistema (SF Pro > Inter > Segoe UI)
inline IDWriteTextFormat* Rotulo(float px) {
    thread_local IDWriteFactory* f = nullptr;
    thread_local std::wstring fam;
    thread_local std::map<int, IDWriteTextFormat*> fs;
    if (!f) DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&f);
    if (!f) return nullptr;
    if (fam.empty()) {
        fam = L"Segoe UI";
        IDWriteFontCollection* c = nullptr;
        if (SUCCEEDED(f->GetSystemFontCollection(&c)) && c) {
            UINT32 i;
            BOOL ex = FALSE;
            for (const wchar_t* t : { L"SF Pro Text", L"Inter" }) {
                c->FindFamilyName(t, &i, &ex);
                if (ex) { fam = t; break; }
            }
            c->Release();
        }
    }
    int k = std::max(6, (int)std::lround(px * 2));  // meio pixel de precisão
    auto it = fs.find(k);
    if (it == fs.end()) {
        IDWriteTextFormat* tf = nullptr;
        f->CreateTextFormat(fam.c_str(), nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                            DWRITE_FONT_STRETCH_NORMAL, k / 2.f, L"en-us", &tf);
        if (tf) {
            tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        it = fs.emplace(k, tf).first;
    }
    return it->second;
}

// dentro do retângulo arredondado, com a margem m (o canto é a distância ao retângulo interior)
inline bool Dentro(D2D1_RECT_F r, float rad, float m, float px, float py) {
    float qx = std::clamp(px, r.left + rad, r.right - rad);
    float qy = std::clamp(py, r.top + rad, r.bottom - rad);
    float ex = px - qx, ey = py - qy;
    return ex * ex + ey * ey <= (rad - m) * (rad - m);
}

}  // namespace interno

// o brilho de um botão redondo ligado (os círculos da Central de Controle): orbe com o destaque à esquerda
// acima, como a luz vindo de cima. O aro fica por conta da cor de base do chamador.
inline void Brilho(ID2D1RenderTarget* rt, D2D1_ELLIPSE e, float k = 1) {
    if (!rt || k <= 0.01f || e.radiusX < 1) return;
    interno::Coleta(rt);
    ID2D1GradientStopCollection* sc = interno::CacheDe().luz;
    if (!sc) return;
    ID2D1RadialGradientBrush* b = nullptr;
    if (SUCCEEDED(rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(e.point, D2D1::Point2F(-e.radiusX * 0.28f, -e.radiusY * 0.32f),
                                                e.radiusX, e.radiusY),
            sc, &b))) {
        b->SetOpacity(k);
        rt->FillEllipse(e, b);
        b->Release();
    }
}

// o interruptor em pílula. t: animação 0..1 (a mola medida do macOS 26 pode passar um pouco de 1; aqui a
// geometria trava em 0..1 e o brilho acompanha o pino, nascendo na borda esquerda dele).
inline void Desenha(ID2D1RenderTarget* rt, D2D1_RECT_F r, bool on, float t, bool dark, bool enabled = true) {
    if (!rt) return;
    const float W = r.right - r.left, H = r.bottom - r.top;
    if (W < 12 || H < 9) return;
    const float ko = enabled ? 1.f : 0.45f;
    const float pos = std::clamp(on ? t : 1 - t, 0.f, 1.f);
    const float rad = H / 2, pad = std::min(1.5f, H * 0.09f);
    // o pino: ~57% da largura e um pouco mais alto que o trilho (o vidro transborda a pílula)
    const float ov = std::min(H * 0.12f, 2.5f);
    float th = std::min(H + 2 * ov, W * 0.57f * 1.08f);
    float tw = std::max(W * 0.57f, th * 0.85f);
    tw = std::min(tw, W - 2 * pad);
    const float travel = W - 2 * pad - tw;
    const float tx = r.left + pad + pos * travel;      // onde o pino está agora
    const float txFim = r.left + pad + travel;         // onde ele fica quando ligado
    const float ty = (r.top + r.bottom) / 2 - th / 2;
    const float tr = th / 2;
    const float cy = (r.top + r.bottom) / 2;
    D2D1_RECT_F thumb{ tx, ty, tx + tw, ty + th };

    // 1. o trilho escuro (nos dois temas, como no botão de referência)
    ID2D1SolidColorBrush* b = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.09f, 0.09f, 0.10f, 0.94f * (enabled ? 1 : 0.6f)), &b))) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), b);
        b->Release();
    }

    // 2. o brilho laranja: radial com o centro na borda esquerda do pino; a própria pílula corta
    if (pos > 0.02f) {
        interno::Coleta(rt);
        ID2D1GradientStopCollection* sc = interno::CacheDe().brilho;
        ID2D1RadialGradientBrush* gb = nullptr;
        if (sc && SUCCEEDED(rt->CreateRadialGradientBrush(
                       D2D1::RadialGradientBrushProperties(D2D1::Point2F(tx, cy), D2D1::Point2F(0, 0),
                                                           W * 0.62f, H * 1.7f),
                       sc, &gb))) {
            gb->SetOpacity(pos * ko);
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), gb);
            gb->Release();
        }
    }

    // 3. a borda do trilho (vidro "clear": só o fio branco e o brilho dos cantos)
    vidro::Borda(rt, r, rad, 1, dark, 1, true);

    // 4. o rótulo "ON" à esquerda: aparece quando o pino já passou da metade, só nos interruptores largos
    //    (a pílula de 36 px do Ajustes não cabe; a caixa é fixa na posição final, e o pino cobre durante a mola)
    if (W >= 46 && pos > 0.5f) {
        const float area = txFim - r.left - 4;
        const float font = std::min(H * 0.40f, area / 1.6f);
        IDWriteTextFormat* tf = font >= 6.5f ? interno::Rotulo(font) : nullptr;
        if (tf) {
            const float a = std::clamp((pos - 0.5f) / 0.4f, 0.f, 1.f) * 0.85f * ko;
            if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, a), &b))) {
                rt->DrawTextW(L"ON", 2, tf, D2D1::RectF(r.left + 2, r.top, txFim - 2, r.bottom), b);
                b->Release();
            }
        }
    }

    // 5. a sombra do pino (o vidro pousa sobre o trilho)
    if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.35f * ko), &b))) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tx, ty + 1.4f, tx + tw, ty + th + 1.4f), tr, tr), b);
        b->Release();
    }

    // 6. o pino de vidro: degradê horizontal (a esquerda deixa o brilho laranja aparecer, a direita é fosco)
    interno::Coleta(rt);
    ID2D1GradientStopCollection* sv = interno::CacheDe().vidro;
    if (sv) {
        ID2D1LinearGradientBrush* bv = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(tx, cy), D2D1::Point2F(tx + tw, cy)), sv, &bv))) {
            bv->SetOpacity(ko);
            rt->FillRoundedRectangle(D2D1::RoundedRect(thumb, tr, tr), bv);
            bv->Release();
        }
    }

    // 7. a trama: disco hachurado à direita (no pino alto) e trama de pontos à esquerda (no pino largo)
    const float R = th * 0.28f;
    const float dcx = tx + tw - th * 0.44f, dcy = cy;
    if (th >= 16 && R >= 3.5f) {
        if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.42f * ko), &b))) {  // o disco
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dcx, dcy), R, R), b);
            b->Release();
        }
        if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.85f * ko), &b))) {  // as hachuras
            const float s = std::max(1.7f, R * 0.44f), n = 0.70710678f;  // 45°, passo proporcional
            for (float o = -R + s * 0.6f; o <= R - s * 0.3f; o += s) {
                float L = std::sqrt(std::max(0.f, R * R - o * o)) * 0.94f;  // o cordo analítico: não precisa clipe
                if (L < 0.6f) continue;
                float px = dcx + n * o, py = dcy + n * o;
                rt->DrawLine(D2D1::Point2F(px - n * L, py + n * L), D2D1::Point2F(px + n * L, py - n * L), b, 1.0f);
            }
            b->Release();
        }
    }
    if (tw >= 26) {  // os pontinhos, só onde cabe (6 × 4 no botão de referência)
        const float s = std::clamp(th * 0.09f, 2.0f, 3.2f);
        const float x0 = tx + 1.8f, x1 = dcx - R - 1.6f, y0 = ty + 2.0f, y1 = ty + th - 2.0f;
        if (x1 > x0 + s && SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.20f * ko), &b))) {
            const int cols = std::min(6, std::max(2, (int)std::floor((x1 - x0) / s) + 1));
            const int rows = std::min(4, std::max(2, (int)std::floor((y1 - y0) / s) + 1));
            for (int i = 0; i < cols; i++)
                for (int j = 0; j < rows; j++) {
                    float px = x0 + (x1 - x0) * i / (cols - 1);
                    float py = y0 + (y1 - y0) * j / (rows - 1);
                    if (!interno::Dentro(thumb, tr, 0.8f, px, py)) continue;
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), 0.75f, 0.75f), b);
                }
            b->Release();
        }
    }

    // 8. a borda de vidro do pino por cima da trama
    vidro::Borda(rt, thumb, tr, 1, dark, 1, true);
}

// a caixa de seleção em vidro: desligada, fosca na cor do tema; ligada, com o brilho laranja e o visto branco
// (a mesma geometria de sempre: quadrado com raio 25%, como as de 14 × 14 do Ajustes e do Finder)
inline void Caixa(ID2D1RenderTarget* rt, D2D1_RECT_F r, bool on, bool dark, bool enabled = true) {
    if (!rt) return;
    const float w = r.right - r.left, h = r.bottom - r.top;
    if (w < 6 || h < 6) return;
    const float ko = enabled ? 1.f : 0.45f;
    const float rad = std::min(w, h) * 0.25f;
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rad, rad);
    ID2D1SolidColorBrush* b = nullptr;
    if (on) {
        if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 0.50f, 0.06f, ko), &b))) {  // a base laranja
            rt->FillRoundedRectangle(rr, b);
            b->Release();
        }
        interno::Coleta(rt);
        ID2D1GradientStopCollection* sc = interno::CacheDe().brilho;
        ID2D1RadialGradientBrush* gb = nullptr;
        if (sc && SUCCEEDED(rt->CreateRadialGradientBrush(
                       D2D1::RadialGradientBrushProperties(D2D1::Point2F(r.left + w * 0.38f, r.top + h * 0.30f),
                                                           D2D1::Point2F(0, 0), w * 0.95f, h * 0.95f),
                       sc, &gb))) {
            gb->SetOpacity(0.95f * ko);
            rt->FillRoundedRectangle(rr, gb);
            gb->Release();
        }
        if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.45f * ko), &b))) {  // o fio de luz do topo
            rt->DrawLine(D2D1::Point2F(r.left + rad, r.top + 0.8f), D2D1::Point2F(r.right - rad, r.top + 0.8f), b, 1.0f);
            b->Release();
        }
        if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, ko), &b))) {  // o visto branco
            const float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
            const float lw = std::max(1.4f, w * 0.115f);
            rt->DrawLine(D2D1::Point2F(r.left + w * 0.25f, cy + h * 0.02f),
                         D2D1::Point2F(r.left + w * 0.43f, cy + h * 0.21f), b, lw);
            rt->DrawLine(D2D1::Point2F(r.left + w * 0.43f, cy + h * 0.21f),
                         D2D1::Point2F(r.left + w * 0.75f, cy - h * 0.25f), b, lw);
            b->Release();
        }
        vidro::Borda(rt, r, rad, 1, dark, 1, true);
    } else {
        const float a = (dark ? 0.13f : 0.96f) * (enabled ? 1 : 0.55f);
        if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, a), &b))) {
            rt->FillRoundedRectangle(rr, b);
            b->Release();
        }
        vidro::Borda(rt, r, rad, 1, dark, 1, false);  // no desligado a borda escura separa do fundo claro
    }
}

}  // namespace interruptor
