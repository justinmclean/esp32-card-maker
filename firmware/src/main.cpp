// Card Maker: the CoreS3-SE invents a card game for a standard deck, explains the rules,
// and plays it against you. The rules engine is engine/cards.h (plain C++, also built on
// the Mac in host/), the opponent is the Monte Carlo player in the same file.

#include <M5Unified.h>
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_partition.h"
#include "model_dir.h"
#include "esp_heap_caps.h"
#define LLM_INT8_ACT 1
#include "llm_s3.h"     // the ESP32-S3 vector kernels; before llm.h
#include "llm.h"
#if __has_include("rule_vocab.h")
#include "rule_vocab.h"   // made by tools/export_model.py with the model
#define HAVE_RULE_MODEL 1
#endif
#include <Preferences.h>
#include "ruletokens.h"

using namespace cards;

// ---- tunables ------------------------------------------------------------------------
static const int AI_PLAYOUTS = 200;     // random games per legal move when the device thinks
static const int AI_PLAYOUTS_COLLECT = 40;   // collecting playouts are slower (meld checks)
static const int TEST_GAMES_QUICK = 100;   // with the rule model: does it end, is it fair
static const int ME = 0, CPU = 1;       // you are player 0, the device player 1

// ---- display basics --------------------------------------------------------------------
static const int BAR_H = 22;
static int W, H;
static const uint16_t TABLE = 0x1325;   // dark green baize (RGB 20, 100, 40)
static const uint16_t CARD_BACK = TFT_NAVY;

// The title on the left, small text on the right. A long title drops to a smaller font,
// so the two never overlap.
static void drawBar(const char *left, const char *right = "", uint16_t bg = TFT_NAVY) {
  auto &d = M5.Display;
  d.fillRect(0, 0, W, BAR_H, bg);
  d.setTextColor(TFT_WHITE, bg);
  d.setFont(&fonts::Font2);
  int rightW = d.textWidth(right);
  d.setTextDatum(middle_right);
  d.drawString(right, W - 6, BAR_H / 2);
  d.setFont(&fonts::FreeSansBold9pt7b);
  if (d.textWidth(left) > W - 18 - rightW) d.setFont(&fonts::Font2);
  d.setTextDatum(middle_left);
  d.drawString(left, 6, BAR_H / 2);
}

// The biggest font the label fits in.
static const lgfx::IFont *const BUTTON_FONTS[] = {&fonts::FreeSansBold12pt7b, &fonts::FreeSansBold9pt7b,
                                                   &fonts::Font2};
// The largest button font (index into BUTTON_FONTS) at which every label fits width w.
static int buttonFont(int w, std::initializer_list<const char *> labels) {
  auto &d = M5.Display;
  int i = 0;
  for (; i < 2; i++) {
    d.setFont(BUTTON_FONTS[i]);
    bool fits = true;
    for (auto l : labels) fits = fits && d.textWidth(l) <= w - 10;
    if (fits) break;
  }
  return i;
}

// minFont: start from this size, so a row of buttons can share one size.
static void drawButton(int x, int y, int w, int h, const char *label, uint16_t fill, int minFont = 0) {
  auto &d = M5.Display;
  d.fillRoundRect(x, y, w, h, 8, fill);
  d.setTextColor(TFT_WHITE, fill);
  d.setTextDatum(middle_center);
  for (int i = minFont; i < 3; i++) {
    d.setFont(BUTTON_FONTS[i]);
    if (d.textWidth(label) <= w - 10) break;
  }
  d.drawString(label, x + w / 2, y + h / 2);
}

struct Rect { int x, y, w, h; bool hit(int tx, int ty) const { return tx >= x && tx < x + w && ty >= y && ty < y + h; } };

// ---- suits and cards --------------------------------------------------------------------
static void drawSuit(int cx, int cy, int s, int suit, uint16_t col) {
  auto &d = M5.Display;
  switch (suit) {
    case 1:   // diamond
      d.fillTriangle(cx, cy - s, cx - s * 3 / 4, cy, cx + s * 3 / 4, cy, col);
      d.fillTriangle(cx, cy + s, cx - s * 3 / 4, cy, cx + s * 3 / 4, cy, col);
      break;
    case 2:   // heart
      d.fillCircle(cx - s / 2, cy - s / 4, s / 2, col);
      d.fillCircle(cx + s / 2, cy - s / 4, s / 2, col);
      d.fillTriangle(cx - s, cy - s / 8, cx + s, cy - s / 8, cx, cy + s, col);
      break;
    case 3:   // spade
      d.fillTriangle(cx, cy - s, cx - s, cy + s / 4, cx + s, cy + s / 4, col);
      d.fillCircle(cx - s / 2, cy + s / 4, s / 2, col);
      d.fillCircle(cx + s / 2, cy + s / 4, s / 2, col);
      d.fillTriangle(cx, cy, cx - s / 3, cy + s, cx + s / 3, cy + s, col);
      break;
    default: {  // club: three round lobes clearly apart, so it never reads as a spade
      int r = std::max(2, s * 2 / 5);
      d.fillCircle(cx, cy - s * 3 / 5, r, col);
      d.fillCircle(cx - s * 3 / 5, cy + s / 8, r, col);
      d.fillCircle(cx + s * 3 / 5, cy + s / 8, r, col);
      d.fillRect(cx - std::max(1, s / 8), cy - s / 4, std::max(2, s / 4), s, col);
      d.fillTriangle(cx, cy + s / 2, cx - s / 2, cy + s, cx + s / 2, cy + s, col);
      break;
    }
  }
}

static uint16_t suitColour(int suit) { return red(suit) ? TFT_RED : TFT_BLACK; }

static void drawCard(int x, int y, int w, int h, Card c, bool faceUp, bool dim = false, bool lift = false) {
  auto &d = M5.Display;
  if (lift) y -= 6;
  if (!faceUp) {
    d.fillRoundRect(x, y, w, h, 4, CARD_BACK);
    d.drawRoundRect(x, y, w, h, 4, TFT_WHITE);
    d.drawRoundRect(x + 3, y + 3, w - 6, h - 6, 3, TFT_SKYBLUE);
    return;
  }
  uint16_t face = dim ? TFT_LIGHTGREY : TFT_WHITE;
  d.fillRoundRect(x, y, w, h, 4, face);
  d.drawRoundRect(x, y, w, h, 4, lift ? TFT_YELLOW : TFT_DARKGREY);
  d.setFont(&fonts::FreeSansBold9pt7b);
  d.setTextDatum(top_left);
  if (is_joker(c)) {
    d.setTextColor(TFT_PURPLE, face);
    d.drawString("JK", x + 3, y + 3);
    d.fillCircle(x + w / 2, y + h * 3 / 5, w / 5, TFT_PURPLE);
    return;
  }
  uint16_t col = suitColour(suit_of(c));
  d.setTextColor(col, face);
  d.drawString(RANK_NAME[rank_of(c)], x + 3, y + 3);
  drawSuit(x + 9, y + 26, 5, suit_of(c), col);
  if (h >= 60) drawSuit(x + w / 2 + 4, y + h * 2 / 3, w / 5, suit_of(c), col);
}

static std::string cardText(Card c) {
  if (is_joker(c)) return "a joker";
  static const char *rk[] = {"2", "3", "4", "5", "6", "7", "8", "9", "10", "jack", "queen", "king", "ace"};
  return std::string(rk[rank_of(c)]) + " of " + SUIT_NAME[suit_of(c)];
}

// ---- the match -----------------------------------------------------------------------
enum Screen { MENU, INVENTING, RULES, PLAYING, HAND_OVER, SAVED, GAME_RULES };
static const char *const FAMILY_LABEL[N_FAMILIES] = {"shedding", "tricks", "collecting", "capturing"};

// ---- saved rule sets ------------------------------------------------------------------------
// Kept in NVS (survives power-off) as token strings, the format in ruletokens.h.
static Preferences prefs;
static const int MAX_SAVED = 24;
static std::vector<std::string> saved;

static void loadSavedList() {
  saved.clear();
  prefs.begin("cardmaker", true);
  int n = prefs.getInt("n", 0);
  for (int i = 0; i < n; i++) {
    char key[8];
    snprintf(key, sizeof key, "r%d", i);
    saved.push_back(prefs.getString(key, "").c_str());
  }
  prefs.end();
}

static void writeSavedList() {
  prefs.begin("cardmaker", false);
  prefs.clear();
  prefs.putInt("n", saved.size());
  for (size_t i = 0; i < saved.size(); i++) {
    char key[8];
    snprintf(key, sizeof key, "r%d", (int)i);
    prefs.putString(key, saved[i].c_str());
  }
  prefs.end();
}

// Saved form: the rule tokens with a fixed placeholder name. The shown name is worked out
// from the rules (rule_name), and a rule name like "Wild Twos" isn't a valid name token.
static std::string savedForm(const Rules &r) {
  Rules c = r;
  c.name = std::string(NAME_A[0]) + " " + NAME_B[0];
  return join(to_tokens(c));
}

static bool isSaved(const Rules &r) {
  std::string t = savedForm(r);
  for (auto &k : saved) {
    Rules o;
    if (from_tokens(split(k), o) && savedForm(o) == t) return true;
  }
  return false;
}

// The name a game shows in the saved list: its rule name, plus "II", "III" ... when an
// earlier saved game has the same name, so no two saved games share a name.
static std::string savedName(size_t k) {
  static const char *const NUMERAL[] = {"", " II", " III", " IV", " V", " VI", " VII", " VIII"};
  Rules r;
  if (!from_tokens(split(saved[k]), r)) return "(unreadable)";
  std::string base = rule_name(r);
  int same = 0;
  for (size_t i = 0; i < k; i++) {
    Rules o;
    if (from_tokens(split(saved[i]), o) && rule_name(o) == base) same++;
  }
  return base + (same < 8 ? NUMERAL[same] : " +");
}

static bool saveRules(const Rules &r) {
  if (isSaved(r) || (int)saved.size() >= MAX_SAVED) return false;
  saved.push_back(savedForm(r));
  writeSavedList();
  return true;
}
static Screen screen = MENU;
static Rng rng(1);
static Rules rules;
static State st;
static int score[2] = {0, 0};
static int handNo = 0;
static std::string message;
static Card trickShow[2];     // the last complete trick, shown until the next card
static bool showTrick = false;
static bool pickingSuit = false;
static bool pickingTake = false;          // capturing: which capture to make with a card
static int selected = -1;                 // the card picked by a first tap; a second tap plays it
static std::vector<Move> takeOptions;
static std::string cpuDrawMsg;            // collecting: the device's draw, shown with its discard
static Card wildCard = 0;
static bool matchOver = false;

static std::vector<Card> sortedHand(int p) {
  std::vector<Card> h = st.hand[p];
  std::sort(h.begin(), h.end(), [](Card a, Card b) {
    int ka = is_joker(a) ? 99 : suit_of(a) * 13 + rank_of(a);
    int kb = is_joker(b) ? 99 : suit_of(b) * 13 + rank_of(b);
    return ka < kb;
  });
  return h;
}

static bool isLegal(Card c, std::vector<Move> &moves) {
  for (auto &m : moves) if (m.kind == Move::PLAY && m.card == c) return true;
  return false;
}

// ---- game screen layout -----------------------------------------------------------------
// Laid out from the real screen size (the CoreS3 is 240 x 320 in this rotation).
static const int OPP_Y = 26, MID_Y = 62, CW = 44, CH = 64;
static int HAND_Y, MSG_Y;
static Rect drawBtn, stockRect, pileRect;
static Rect takeRect(int i) { return {16, MID_Y + 4 + i * 40, W - 32, 34}; }
static int pileX() { return W / 2 + 6; }
static int stockX() { return W / 2 - CW - 10; }
static Rect suitRect(int su) { int x0 = (W - 216) / 2; return {x0 + su * 56, H / 2 - 20, 48, 52}; }
static std::vector<Rect> handRects;
static std::vector<Card> handCards;

static void scoreText(char *buf, int n) {
  // Trailing spaces leave room for the "?" at the bar's right edge.
  if (rules.scoring == S_WIN_HAND) snprintf(buf, n, "hand %d     ", handNo);
  else snprintf(buf, n, "%d - %d     ", score[ME], score[CPU]);
}

static void drawGame() {
  auto &d = M5.Display;
  d.startWrite();
  char sc[32];
  scoreText(sc, sizeof sc);
  drawBar(rules.name.c_str(), sc);
  // Tap the bar for the rules: a "?" at its right edge says so.
  d.fillCircle(W - 10, BAR_H / 2, 8, TFT_WHITE);
  d.setTextColor(TFT_NAVY, TFT_WHITE);
  d.setFont(&fonts::Font2);
  d.setTextDatum(middle_center);
  d.drawString("?", W - 10, BAR_H / 2 + 1);
  d.fillRect(0, BAR_H, W, H - BAR_H, TABLE);

  // The device's hand: card backs.
  int n = st.hand[CPU].size();
  int step = n > 1 ? std::min(14, (W - 110 - 22) / (n - 1)) : 0;
  for (int i = 0; i < n; i++) drawCard(8 + i * step, OPP_Y, 22, 28, 0, false);
  d.setFont(&fonts::Font2);
  d.setTextColor(TFT_WHITE, TABLE);
  d.setTextDatum(middle_right);
  char buf[48];
  if (rules.family == TRICKS) snprintf(buf, sizeof buf, "tricks %d-%d", st.tricks[CPU], st.tricks[ME]);
  else if (rules.family == CAPTURE) {
    int a = rules.aim == AIM_CARDS ? 0 : rules.aim == AIM_SPADES ? 1 : 2;
    const int *v[] = {st.taken, st.spades, st.points};
    snprintf(buf, sizeof buf, "%s %d-%d", a == 0 ? "cards" : a == 1 ? "spades" : "points",
             v[a][CPU] + (rules.sweep ? st.sweeps[CPU] : 0), v[a][ME] + (rules.sweep ? st.sweeps[ME] : 0));
  }
  else snprintf(buf, sizeof buf, "%d card%s", n, n == 1 ? "" : "s");
  d.drawString(buf, W - 6, OPP_Y + 14);
  if (rules.family == TRICKS || rules.family == CAPTURE) {
    d.setTextDatum(middle_right);
    d.drawString("(me-you)", W - 6, OPP_Y + 30);
  }

  std::vector<Move> moves;
  bool myTurn = st.winner < 0 && st.to_move == ME && screen == PLAYING;
  if (myTurn) legal_moves(st, moves);

  if (rules.family == SHED) {
    drawCard(stockX(), MID_Y + 10, CW + 4, CH + 6, 0, false);            // the stock
    d.setTextDatum(top_center);
    snprintf(buf, sizeof buf, "%d left", (int)st.stock.size());
    d.drawString(buf, stockX() + (CW + 4) / 2, MID_Y + CH + 20);
    drawCard(pileX(), MID_Y + 10, CW + 4, CH + 6, st.pile.back(), true);  // the pile
    Card top = st.pile.back();
    if (is_joker(top) || suit_of(top) != st.suit || st.free_play) {
      d.setTextDatum(top_center);
      if (st.free_play) d.drawString("any card", pileX() + (CW + 4) / 2, MID_Y + CH + 20);
      else drawSuit(pileX() + (CW + 4) / 2, MID_Y + CH + 30, 8, st.suit, red(st.suit) ? TFT_RED : TFT_WHITE);
    }
    if (myTurn && moves[0].kind != Move::PLAY)
      drawButton(drawBtn.x, drawBtn.y, drawBtn.w, drawBtn.h, moves[0].kind == Move::DRAW ? "Draw" : "Pass", TFT_MAROON);

  } else if (rules.family == COLLECT) {
    stockRect = {stockX(), MID_Y + 10, CW + 4, CH + 6};
    pileRect = {pileX(), MID_Y + 10, CW + 4, CH + 6};
    bool drawing = myTurn && st.phase == 0;
    drawCard(stockRect.x, stockRect.y, stockRect.w, stockRect.h, 0, false);
    if (!st.pile.empty()) drawCard(pileRect.x, pileRect.y, pileRect.w, pileRect.h, st.pile.back(), true);
    if (drawing) {   // both can be tapped
      d.drawRoundRect(stockRect.x - 2, stockRect.y - 2, stockRect.w + 4, stockRect.h + 4, 5, TFT_YELLOW);
      d.drawRoundRect(pileRect.x - 2, pileRect.y - 2, pileRect.w + 4, pileRect.h + 4, 5, TFT_YELLOW);
    }
    d.setFont(&fonts::Font2);
    d.setTextColor(TFT_WHITE, TABLE);
    d.setTextDatum(top_center);
    snprintf(buf, sizeof buf, "stock %d", (int)st.stock.size());
    d.drawString(buf, stockX() + (CW + 4) / 2, MID_Y + CH + 20);
    d.drawString("discard", pileX() + (CW + 4) / 2, MID_Y + CH + 20);
  } else if (rules.family == CAPTURE) {
    int n = st.table.size(), per = 6, tw = 34, th = 48;
    int stepX = (W - 16 - tw) / (per - 1);
    for (int i = 0; i < n; i++)
      drawCard(8 + (i % per) * stepX, MID_Y + 4 + (i / per) * (th + 6), tw, th, st.table[i], true);
    d.setFont(&fonts::Font2);
    d.setTextColor(TFT_WHITE, TABLE);
    if (!n) { d.setTextDatum(middle_center); d.drawString("the table is empty", W / 2, MID_Y + 40); }
    d.setTextDatum(top_left);
    snprintf(buf, sizeof buf, "stock %d", (int)st.stock.size());
    d.drawString(buf, 8, MSG_Y - 16);
  } else {
    d.setTextDatum(middle_left);
    if (st.trump >= 0) {
      d.drawString("trumps", 8, MID_Y + 8);
      drawSuit(26, MID_Y + 34, 11, st.trump, red(st.trump) ? TFT_RED : TFT_WHITE);
    } else {
      d.drawString("no trumps", 8, MID_Y + 8);
    }
    int tx = W / 2 - 10;
    if (st.trick_open) {
      drawCard(tx, MID_Y + 10, CW + 4, CH + 6, st.led, true);
    } else if (showTrick) {
      drawCard(tx - 24, MID_Y + 6, CW + 4, CH + 6, trickShow[0], true);
      drawCard(tx + 24, MID_Y + 20, CW + 4, CH + 6, trickShow[1], true);
    }
  }

  // Message line.
  d.setFont(&fonts::Font2);
  if (d.textWidth(message.c_str()) > W - 12) d.setFont(&fonts::Font0);   // long: smaller
  d.setTextDatum(middle_left);
  d.setTextColor(TFT_YELLOW, TABLE);
  d.drawString(message.c_str(), 6, MSG_Y + 8);

  // Your hand, overlapped to fit.
  handCards = sortedHand(ME);
  handRects.clear();
  n = handCards.size();
  step = n > 1 ? std::min(CW + 4, (W - 16 - CW) / (n - 1)) : 0;
  for (int i = 0; i < n; i++) {
    Card c = handCards[i];
    bool legal = myTurn && isLegal(c, moves);
    int x = 8 + i * step;
    if (c == selected) {   // picked: lifted higher, with a cyan edge
      drawCard(x, HAND_Y - 10, CW, CH, c, true, false, false);
      d.drawRoundRect(x, HAND_Y - 10, CW, CH, 4, TFT_CYAN);
      d.drawRoundRect(x + 1, HAND_Y - 9, CW - 2, CH - 2, 4, TFT_CYAN);
    } else {
      drawCard(x, HAND_Y, CW, CH, c, true, myTurn && !legal, legal);
    }
    handRects.push_back({x, HAND_Y - 6, i == n - 1 ? CW : step, CH + 6});
  }
  if (pickingSuit) {
    Rect a = suitRect(0);
    d.fillRoundRect(a.x - 10, a.y - 26, 232, 88, 10, TFT_DARKGREY);
    d.setTextColor(TFT_WHITE, TFT_DARKGREY);
    d.setTextDatum(top_center);
    d.drawString("Name the next suit", W / 2, a.y - 20);
    for (int su = 0; su < 4; su++) {
      Rect b = suitRect(su);
      d.fillRoundRect(b.x, b.y, b.w, b.h, 6, TFT_WHITE);
      drawSuit(b.x + b.w / 2, b.y + b.h / 2, 13, su, suitColour(su));
    }
  }
  if (pickingTake) {
    d.fillRect(0, MID_Y - 4, W, takeOptions.size() * 40 + 8, TFT_DARKGREY);
    for (size_t i = 0; i < takeOptions.size() && i < 4; i++) {
      std::string label = "take";
      for (size_t k = 0; k < st.table.size(); k++)
        if (takeOptions[i].take >> k & 1) label += " " + card_name(st.table[k]);
      Rect b = takeRect(i);
      drawButton(b.x, b.y, b.w, b.h, label.c_str(), TFT_MAROON);
    }
  }
  d.endWrite();
}

// ---- rules screen: wrapped text in a tall canvas, swipe to scroll ------------------------
static M5Canvas page(&M5.Display);
static int pageH = 0, viewY = 0;
static const int RULES_BTN = 46;
static Rect playBtn, saveBtn, anotherBtn, menuBtn;
static void showMenu();

static void layoutRules() {
  page.fillScreen(TFT_BLACK);
  page.setTextDatum(top_left);
  int y = 6;
  std::string text = rules_text(rules);
  size_t start = 0;
  bool firstLine = true;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(start, end - start);
    start = end + 1;
    if (firstLine) { firstLine = false; continue; }   // the name is in the bar
    if (line.empty()) { y += 6; continue; }
    page.setFont(&fonts::Font2);
    page.setTextColor(TFT_WHITE, TFT_BLACK);
    int lh = page.fontHeight() + 2, x = 0;
    size_t p = 0;
    while (p < line.size()) {
      size_t q = line.find(' ', p + 1);
      if (q == std::string::npos) q = line.size();
      std::string word = line.substr(p, q - p);
      int w = page.textWidth(word.c_str());
      if (x > 0 && x + w > W - 16) {
        y += lh; x = 0;
        if (word[0] == ' ') word.erase(0, 1);
        w = page.textWidth(word.c_str());
      }
      page.drawString(word.c_str(), 8 + x, y);
      x += w;
      p = q;
    }
    y += lh + 4;
  }
  pageH = y + 4;
  viewY = 0;
}

static void pushRules() {
  int vh = H - BAR_H - RULES_BTN;
  if (viewY > pageH - vh) viewY = pageH - vh;
  if (viewY < 0) viewY = 0;
  M5.Display.setClipRect(0, BAR_H, W, vh);
  page.pushSprite(0, BAR_H - viewY);
  M5.Display.clearClipRect();
}

static void showRules() {
  screen = RULES;
  drawBar(rules.name.c_str(), FAMILY_LABEL[rules.family]);
  layoutRules();
  M5.Display.fillRect(0, H - RULES_BTN, W, RULES_BTN, TFT_BLACK);
  int bw = (W - 30) / 4, by = H - RULES_BTN + 4, bh = RULES_BTN - 8;
  playBtn = {6, by, bw, bh};
  saveBtn = {12 + bw, by, bw, bh};
  anotherBtn = {18 + 2 * bw, by, bw, bh};
  menuBtn = {24 + 3 * bw, by, bw, bh};
  bool done = isSaved(rules);
  int f = buttonFont(bw, {"Play", done ? "Saved" : "Save", "New", "Menu"});
  drawButton(playBtn.x, playBtn.y, bw, bh, "Play", TFT_DARKGREEN, f);
  drawButton(saveBtn.x, saveBtn.y, bw, bh, done ? "Saved" : "Save", done ? TFT_DARKGREY : TFT_NAVY, f);
  drawButton(anotherBtn.x, anotherBtn.y, bw, bh, "New", TFT_MAROON, f);
  drawButton(menuBtn.x, menuBtn.y, bw, bh, "Menu", TFT_DARKGREY, f);
  pushRules();
}

// ---- menu ---------------------------------------------------------------------------------
static Rect inventBtn, savedBtn;
static void showMenu() {
  inventBtn = {16, H / 2 + 6, W - 32, 56};
  savedBtn = {16, H / 2 + 74, W - 32, 48};
  screen = MENU;
  M5.Display.fillScreen(TABLE);
  drawBar("Card Maker");
  M5.Display.setTextColor(TFT_WHITE, TABLE);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setFont(&fonts::Font2);
  M5.Display.drawString("I make up a card game,", W / 2, 60);
  M5.Display.drawString("explain the rules, and play you.", W / 2, 80);
  for (int su = 0; su < 4; su++) drawSuit(W / 2 - 75 + su * 50, 112, 12, su, red(su) ? TFT_RED : TFT_BLACK);
  drawButton(inventBtn.x, inventBtn.y, inventBtn.w, inventBtn.h, "Invent a game", TFT_MAROON);
  if (!saved.empty()) {
    char label[32];
    snprintf(label, sizeof label, "Saved games (%d)", (int)saved.size());
    drawButton(savedBtn.x, savedBtn.y, savedBtn.w, savedBtn.h, label, TFT_NAVY);
  }
}

// ---- saved games list -------------------------------------------------------------------------
static const int ROW_H = 34, ROWS = 7;
static int savedPage = 0;
static Rect rowRect(int i) { return {0, BAR_H + 4 + i * ROW_H, W - 44, ROW_H - 2}; }
static Rect delRect(int i) { return {W - 40, BAR_H + 6 + i * ROW_H, 34, ROW_H - 6}; }
static Rect backBtn, moreBtn;

static void showSaved() {
  screen = SAVED;
  int pages = std::max(1, ((int)saved.size() + ROWS - 1) / ROWS);
  if (savedPage >= pages) savedPage = pages - 1;
  auto &d = M5.Display;
  d.fillScreen(TFT_BLACK);
  char right[16];
  snprintf(right, sizeof right, "%d of %d", (int)saved.size(), MAX_SAVED);
  drawBar("Saved games", right);
  for (int i = 0; i < ROWS; i++) {
    int k = savedPage * ROWS + i;
    if (k >= (int)saved.size()) break;
    Rules r;
    bool ok = from_tokens(split(saved[k]), r);
    if (ok) r.name = rule_name(r);
    Rect a = rowRect(i), x = delRect(i);
    d.fillRoundRect(a.x + 4, a.y, a.w - 4, a.h, 6, TFT_DARKGREEN);
    d.setTextColor(TFT_WHITE, TFT_DARKGREEN);
    d.setFont(&fonts::Font2);
    d.setTextDatum(middle_left);
    d.drawString(savedName(k).c_str(), a.x + 10, a.y + a.h / 2);
    d.setTextDatum(middle_right);
    d.drawString(ok ? FAMILY_LABEL[r.family] : "", a.x + a.w - 6, a.y + a.h / 2);
    d.fillRoundRect(x.x, x.y, x.w, x.h, 6, TFT_MAROON);
    d.setTextColor(TFT_WHITE, TFT_MAROON);
    d.setTextDatum(middle_center);
    d.drawString("X", x.x + x.w / 2, x.y + x.h / 2);
  }
  int bw = (W - 18) / 2, by = H - 44;
  backBtn = {6, by, bw, 40};
  moreBtn = {12 + bw, by, bw, 40};
  drawButton(backBtn.x, backBtn.y, bw, 40, "Back", TFT_DARKGREY);
  if (pages > 1) drawButton(moreBtn.x, moreBtn.y, bw, 40, "More", TFT_NAVY);
}

static void openSaved(int k) {
  if (k < 0 || k >= (int)saved.size()) return;
  Rules r;
  if (!from_tokens(split(saved[k]), r)) return;
  r.name = savedName(k);
  rules = r;
  score[0] = score[1] = 0;
  handNo = 0;
  matchOver = false;
  Serial.printf("loaded saved game %d: %s\n", k, rules.name.c_str());
  showRules();
}

static void deleteSaved(int k) {
  if (k < 0 || k >= (int)saved.size()) return;
  Serial.printf("deleted saved game %d\n", k);
  saved.erase(saved.begin() + k);
  writeSavedList();
  if (saved.empty()) showMenu(); else showSaved();
}

// ---- inventing ----------------------------------------------------------------------------
// ---- the rule-set model ---------------------------------------------------------------------
// A small model (tools/export_model.py) that writes rule sets as tokens, trained on rule sets
// that passed the full self-play test on the Mac. It sits 0x750000 into the "model" partition,
// after the recipe, bard, cocktail and sprite models (0x8E0000 in flash). It is required: random rule sets pass the self-play
// test half as often and play worse, so there is no fallback.
static const size_t RULE_MODEL_OFFSET = 0x750000;   // within the "model" partition (packed layout)
static const float RULE_TEMPERATURE = 1.3f;          // Mac test: more variety, same pass rate
static Model model;
static Scratch sc;
static bool haveModel = false;

static bool loadRuleModel() {
#ifdef HAVE_RULE_MODEL
  const esp_partition_t *part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "model");
  size_t off = model_dir_find(part, "card", RULE_MODEL_OFFSET);   // the lookup table, else the fixed offset
  if (!part || part->size <= off) return false;
  const void *base;
  esp_partition_mmap_handle_t h;
  if (esp_partition_mmap(part, off, part->size - off,
                         ESP_PARTITION_MMAP_DATA, &base, &h) != ESP_OK) return false;
  if (llm_load((const uint8_t *)base, &model) || model.out_vocab != RULE_VOCAB) return false;
  Cfg *c = &model.c;
  int D = c->dim, L = c->n_layers, P = c->ple_dim, F = c->ffn, S = c->seq_len;
  auto ps = [](size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); };
  sc.x = (float *)ps(D * 4); sc.h = (float *)ps((F > D ? F : D) * 4); sc.qkv = (float *)ps(3 * D * 4);
  sc.att = (float *)ps(D * 4); sc.g1 = (float *)ps(F * 4); sc.g2 = (float *)ps((P > F ? P : F) * 4);
  sc.ple = (float *)ps(L * P * 4); sc.tmpP = (float *)ps(L * P * 4); sc.trow = (float *)ps(L * P * 4);
  sc.scores = (float *)ps(S * 4); sc.logits = (float *)ps(model.out_vocab * 4);
  // The attention cache in 8-bit keys and 16-bit values (LLM_KV_QUANT), in place of floats.
  void *kv = ps(llm_kv_quant_bytes(&model));
  if (!kv || !sc.logits) return false;
  llm_kv_quant_bind(&model, &sc, kv, NULL, NULL);
  // The S3's vector instructions on both cores, weights in PSRAM: internal RAM stays free for
  // the game. If this fails, the portable code still runs, more slowly.
  int n = llm_s3_init(&model, NULL, 1, 0);
  Serial.printf("rule model loaded: D=%d L=%d vocab=%d, llm_s3_init %d\n", D, L, model.out_vocab, n);
  return true;
#else
  return false;
#endif
}

// Write one rule set with the model, a field at a time, only ever allowing the tokens of
// the next field, so the result always parses (from_tokens may still refuse a combination
// the engine can't play, such as dealing more cards than the deck holds).
static bool modelRules(Rules &out, int family) {
#ifdef HAVE_RULE_MODEL
  std::vector<std::string> toks;
  int pos = 0, fam = -1;
  llm_forward(&model, RULE_EOT, pos++, &sc);
  for (int step = 0;; step++) {
    char prefix[32];
    if (step == 0) snprintf(prefix, sizeof prefix, "family=%s", family >= 0 ? FAMILY_NAME[family] : "");
    else if (step - 1 < RULE_N_FIELDS[fam]) snprintf(prefix, sizeof prefix, "%s=", RULE_FIELD[fam][step - 1]);
    else break;
    size_t n = strlen(prefix);
    float mx = -1e30f, sum = 0.f;
    for (int v = 0; v < RULE_VOCAB; v++)
      if (!strncmp(RULE_TOKEN[v], prefix, n) && sc.logits[v] > mx) mx = sc.logits[v];
    static float pr[RULE_VOCAB];
    for (int v = 0; v < RULE_VOCAB; v++) {
      pr[v] = strncmp(RULE_TOKEN[v], prefix, n) ? 0.f : expf((sc.logits[v] - mx) / RULE_TEMPERATURE);
      sum += pr[v];
    }
    float r = (esp_random() / 4294967296.0f) * sum;
    int tok = -1;
    for (int v = 0; v < RULE_VOCAB; v++) { if (pr[v] > 0) { tok = v; r -= pr[v]; if (r <= 0) break; } }
    if (tok < 0) return false;
    toks.push_back(RULE_TOKEN[tok]);
    if (step == 0)
      for (int f = 0; f < RULE_FAMILIES; f++) if (!strcmp(RULE_TOKEN[tok], RULE_FAMILY[f])) fam = f;
    if (fam < 0) return false;
    llm_forward(&model, tok, pos++, &sc);
  }
  Serial.printf("model: %s\n", join(toks).c_str());
  if (!from_tokens(toks, out)) return false;
  out.name = rule_name(out);   // a name from the rules, not the model's two random words
  return true;
#else
  return false;
#endif
}

static void invent(int family = -1) {
  screen = INVENTING;
  M5.Display.fillScreen(TABLE);
  if (!haveModel) {
    drawBar("No rule model");
    M5.Display.setTextColor(TFT_WHITE, TABLE);
    M5.Display.setTextDatum(middle_center);
    M5.Display.setFont(&fonts::Font2);
    M5.Display.drawString("Flash it from the Mac:", W / 2, 110);
    M5.Display.drawString("pio run -t upload_model", W / 2, 134);
    Serial.println("no rule model: pio run -t upload_model");
    delay(3000);
    showMenu();
    return;
  }
  drawBar("Inventing a game...");
  int64_t t0 = esp_timer_get_time();
  for (int tries = 1;; tries++) {
    Rules r;
    if (!modelRules(r, family)) { Serial.println("model: not a playable rule set"); continue; }
    char buf[48];
    snprintf(buf, sizeof buf, "trying idea %d: %s", tries, FAMILY_LABEL[r.family]);
    M5.Display.fillRect(0, 100, W, 30, TABLE);
    M5.Display.setTextColor(TFT_WHITE, TABLE);
    M5.Display.setTextDatum(middle_center);
    M5.Display.setFont(&fonts::Font2);
    M5.Display.drawString(buf, W / 2, 114);
    // Only the quick checks (it ends, it's fair): the model already learned from rule sets
    // that passed the skill games on the Mac.
    Report rep = test_rules(r, rng.next(), TEST_GAMES_QUICK, 0, 0);
    Serial.printf("idea %d (%s): %s\n", tries, r.name.c_str(), rep.why.c_str());
    if (rep.ok) {
      rules = r;
      Serial.printf("kept after %d ideas, %.1f s\n%s\n%s\n", tries,
                    (esp_timer_get_time() - t0) / 1e6, to_json(rules).c_str(), rules_text(rules).c_str());
      break;
    }
  }
  score[ME] = score[CPU] = 0;
  handNo = 0;
  matchOver = false;
  showRules();
}

// ---- playing -------------------------------------------------------------------------------
static void startHand() {
  screen = PLAYING;
  selected = -1;
  handNo++;
  st = deal(rules, rng, (handNo + 1) % 2);   // you lead the first hand
  showTrick = false;
  pickingSuit = false;
  message = st.to_move == ME ? "Your turn" : "My turn";
  drawGame();
}

static void drawHandOver() {
  drawGame();
  int bw = (W - 18) / 2;
  M5.Display.fillRect(0, HAND_Y - 8, W, H - HAND_Y + 8, TABLE);
  drawButton(6, HAND_Y + 4, bw, 56, matchOver ? "New game" : "Next", TFT_DARKGREEN);
  drawButton(12 + bw, HAND_Y + 4, bw, 56, "Rules", TFT_MAROON);
}

// ---- the rules during a game: tap the bar; Back returns to exactly where you were ------------
static Screen gameScreen = PLAYING;
static Rect backGameBtn, saveGameBtn, quitBtn;

static void showGameRules() {
  if (screen != GAME_RULES) gameScreen = screen;   // redrawn after Save: keep the game
  screen = GAME_RULES;
  pickingSuit = pickingTake = false;
  drawBar(rules.name.c_str(), FAMILY_LABEL[rules.family]);
  layoutRules();
  M5.Display.fillRect(0, H - RULES_BTN, W, RULES_BTN, TFT_BLACK);
  int by = H - RULES_BTN + 4, bh = RULES_BTN - 8, bw = (W - 24) / 2, sw = (W - 24 - bw) / 2;
  backGameBtn = {6, by, bw, bh};
  saveGameBtn = {12 + bw, by, sw, bh};
  quitBtn = {18 + bw + sw, by, W - 24 - bw - sw, bh};
  drawButton(backGameBtn.x, by, bw, bh, "Back to game", TFT_DARKGREEN);
  bool done = isSaved(rules);
  drawButton(saveGameBtn.x, by, saveGameBtn.w, bh, done ? "Saved" : "Save", done ? TFT_DARKGREY : TFT_NAVY);
  drawButton(quitBtn.x, by, quitBtn.w, bh, "Quit", TFT_MAROON);
  pushRules();
  Serial.println("showing the rules");
}

static void backToGame() {
  screen = gameScreen;
  if (screen == HAND_OVER) drawHandOver(); else drawGame();
}

static void endHand() {
  int w = st.winner;
  bool done = true;
  if (rules.scoring == S_CARDS_LEFT && w < 2) {
    score[1 - w] += st.hand[1 - w].size();
    done = score[1 - w] >= rules.target;
  } else if (rules.scoring == S_PER_HAND && w < 2) {
    score[w]++;
    done = score[w] >= rules.target;
  }
  matchOver = done;
  if (w == 2) message = "A draw.";
  else if (done) message = w == ME ? "You win the game!" : "I win the game!";
  else message = w == ME ? "You win the hand." : "I win the hand.";
  screen = HAND_OVER;
  drawHandOver();
  Serial.printf("hand %d over: %s (score you %d, me %d)\n", handNo, message.c_str(), score[ME], score[CPU]);
}

static void describe(int p, const Move &m, const State &before) {
  std::string who = p == ME ? "You" : "I";
  if (rules.family == COLLECT) {
    if (m.kind == Move::DRAW && m.card == 1) message = who + " took the " + cardText(before.pile.back());
    else if (m.kind == Move::DRAW && p == ME) message = "You drew the " + cardText(st.hand[ME].back());
    else if (m.kind == Move::DRAW) message = who + " drew from the stock";
    else if (m.kind == Move::PLAY) message = who + " discarded the " + cardText(m.card);
    else message = "Nobody can draw";
    return;
  }
  if (rules.family == CAPTURE && m.kind == Move::PLAY) {
    message = who + " played the " + cardText(m.card);
    if (m.take) {
      message += " and took";
      for (size_t k = 0; k < before.table.size(); k++)
        if (m.take >> k & 1) message += " " + card_name(before.table[k]);
      if (st.table.empty() && rules.sweep) message += ": a sweep";
    }
    return;
  }
  if (m.kind == Move::PLAY) {
    message = who + (p == ME ? " played the " : " played the ") + cardText(m.card);
    if (m.suit >= 0) message += std::string(", ") + SUIT_NAME[m.suit] + " next";
  } else if (m.kind == Move::DRAW) {
    int drew = (int)st.hand[p].size() - (int)before.hand[p].size();
    if (st.pile.size() > before.pile.size()) message = who + " drew and played the " + cardText(st.pile.back());
    else message = who + (drew == 1 ? " drew a card" : " drew cards");
  } else {
    message = who + " passed";
  }
}

static void doMove(const Move &m) {
  int p = st.to_move;
  selected = -1;
  State before = st;
  if (rules.family == TRICKS && st.trick_open) {
    trickShow[0] = st.led;
    trickShow[1] = m.card;
  }
  apply(st, m, rng);
  describe(p, m, before);
  // Collecting: the device draws then discards; show both together.
  if (rules.family == COLLECT && p == CPU) {
    if (m.kind == Move::DRAW) cpuDrawMsg = message;
    else if (!cpuDrawMsg.empty()) {
      message = cpuDrawMsg + ", discarded the " + cardText(m.card);
      cpuDrawMsg.clear();
    }
  }
  if (rules.family == TRICKS) {
    showTrick = !st.trick_open && before.trick_open;
    if (showTrick) message += st.leader == ME ? ". Your trick." : ". My trick.";
  }
  Serial.printf("%s\n", message.c_str());
  if (st.winner >= 0) { endHand(); return; }
  if (st.to_move == ME) message += rules.family == SHED && p == ME ? ". You go again." : "";
  if (rules.family == COLLECT && st.to_move == ME && p == ME && st.phase == 1)
    message += ": discard one";
  drawGame();
}

static void cpuTurn() {
  delay(600);   // let you see the table before the device moves
  int64_t t0 = esp_timer_get_time();
  Move m = monte_carlo_move(st, rng, rules.family == COLLECT ? AI_PLAYOUTS_COLLECT : AI_PLAYOUTS);
  Serial.printf("(thought for %.2f s) ", (esp_timer_get_time() - t0) / 1e6);
  doMove(m);
}

static void myCard(Card c) {
  std::vector<Move> moves;
  legal_moves(st, moves);
  // Capturing: a card that can capture in more than one way asks which.
  takeOptions.clear();
  for (auto &m : moves) if (m.kind == Move::PLAY && m.card == c && m.take) takeOptions.push_back(m);
  if (takeOptions.size() > 1) {
    if (takeOptions.size() > 4) takeOptions.resize(4);
    pickingTake = true;
    Serial.printf("choose a capture: %d ways\n", (int)takeOptions.size());
    drawGame();
    return;
  }
  for (auto &m : moves) {
    if (m.kind != Move::PLAY || m.card != c) continue;
    if (m.suit >= 0) {
      pickingSuit = true;
      wildCard = c;
      Serial.println("choose a suit");
      drawGame();
      return;
    }
    doMove(m);
    return;
  }
  message = "You can't play that card";
  Serial.println(message.c_str());
  drawGame();
}

static void myDraw() {
  std::vector<Move> moves;
  legal_moves(st, moves);
  if (moves[0].kind != Move::PLAY) doMove(moves[0]);
}

// Collecting: take from the stock (0) or the discard pile (1).
static void myCollectDraw(int from) {
  if (rules.family != COLLECT || st.phase != 0 || st.to_move != ME) return;
  std::vector<Move> moves;
  legal_moves(st, moves);
  for (auto &m : moves) if (m.kind == Move::DRAW && m.card == from) { doMove(m); return; }
}

static void myTake(int i) {
  if (!pickingTake || i < 0 || i >= (int)takeOptions.size()) return;
  pickingTake = false;
  doMove(takeOptions[i]);
}

static void mySuit(int su) {
  if (!pickingSuit) return;   // only after tapping a wild card
  pickingSuit = false;
  doMove({Move::PLAY, wildCard, (int8_t)su});
}

// ---- serial: drive a whole game from a computer ----------------------------------------------
static void printHand() {
  auto h = sortedHand(ME);
  Serial.print("your hand:");
  for (size_t i = 0; i < h.size(); i++) Serial.printf(" %d:%s", (int)i, card_name(h[i]).c_str());
  if (rules.family == SHED) Serial.printf("   pile: %s (%s)", card_name(st.pile.back()).c_str(),
                                          st.free_play ? "any" : SUIT_NAME[st.suit]);
  else if (rules.family == COLLECT)
    Serial.printf("   discard: %s  phase: %s", st.pile.empty() ? "-" : card_name(st.pile.back()).c_str(),
                  st.phase == 0 ? "draw" : "discard");
  else if (rules.family == CAPTURE) {
    Serial.print("   table:");
    for (Card c : st.table) Serial.printf(" %s", card_name(c).c_str());
  }
  else if (st.trick_open) Serial.printf("   led: %s", card_name(st.led).c_str());
  Serial.println();
}

// "shot": send the screen as raw RGB565 rows, for checking the layout on a computer.
static void screenshot() {
  static uint16_t row[320];
  Serial.printf("SHOT %d %d\n", W, H);
  for (int y = 0; y < H; y++) {
    M5.Display.readRect(0, y, W, 1, row);
    Serial.write((const uint8_t *)row, W * 2);
  }
  Serial.flush();
}

static void serialCommand(char *line) {
  if (!strcmp(line, "shot")) { screenshot(); return; }
  if (!strcmp(line, "invent")) { invent(); return; }
  if (!strncmp(line, "invent ", 7)) {
    for (int f = 0; f < N_FAMILIES; f++) if (!strcmp(line + 7, FAMILY_NAME[f])) invent(f);
    return;
  }
  if (!strcmp(line, "showrules") && (screen == PLAYING || screen == HAND_OVER)) { showGameRules(); return; }
  if (!strcmp(line, "back") && screen == GAME_RULES) { backToGame(); return; }
  if (!strcmp(line, "menu") || !strcmp(line, "quit")) { showMenu(); return; }
  if (!strcmp(line, "save")) {
    Serial.println(saveRules(rules) ? "saved" : "not saved (already saved, or full)");
    if (screen == RULES) showRules();
    else if (screen == GAME_RULES) showGameRules();
    return;
  }
  if (!strcmp(line, "saved")) {
    for (size_t i = 0; i < saved.size(); i++) Serial.printf("%d: %s\n", (int)i, saved[i].c_str());
    showSaved();
    return;
  }
  if (!strncmp(line, "load ", 5)) { openSaved(atoi(line + 5)); return; }
  if (!strncmp(line, "delete ", 7)) { deleteSaved(atoi(line + 7)); return; }
  if (!strcmp(line, "rules")) { Serial.println(rules_text(rules).c_str()); return; }
  if (!strcmp(line, "next") || !strcmp(line, "start")) {
    if (screen == RULES || (screen == HAND_OVER && !matchOver)) startHand();
    else if (screen == HAND_OVER) { score[ME] = score[CPU] = 0; handNo = 0; matchOver = false; startHand(); }
    return;
  }
  if (screen != PLAYING || st.to_move != ME) { Serial.println("not your turn"); return; }
  if (!strncmp(line, "pick ", 5)) {   // what a first tap on a card does
    auto h = sortedHand(ME);
    int i = atoi(line + 5);
    if (i >= 0 && i < (int)h.size()) {
      selected = h[i];
      message = std::string(rules.family == COLLECT ? "Discard" : "Play") + " the " + cardText(h[i]) +
                "? Tap again";
      drawGame();
    }
    return;
  }
  if (!strncmp(line, "play ", 5)) {
    int i = atoi(line + 5);
    auto h = sortedHand(ME);
    if (i >= 0 && i < (int)h.size()) myCard(h[i]);
  } else if (!strcmp(line, "stock")) {
    myCollectDraw(0);
  } else if (!strcmp(line, "discard")) {
    myCollectDraw(1);
  } else if (!strncmp(line, "take ", 5)) {
    myTake(atoi(line + 5));
  } else if (!strcmp(line, "draw") || !strcmp(line, "pass")) {
    myDraw();
  } else if (!strncmp(line, "suit ", 5)) {
    for (int su = 0; su < 4; su++) if (!strcmp(line + 5, SUIT_NAME[su])) mySuit(su);
  } else if (!strcmp(line, "hand")) {
    printHand();
  }
}

static bool readSerialLine(char *buf, int cap) {
  static int len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (!len) continue;
      buf[len] = 0; len = 0;
      return true;
    }
    if (len < cap - 1) buf[len++] = c;
  }
  return false;
}

// ---- setup / loop ------------------------------------------------------------------------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Display.setRotation(1);
  W = M5.Display.width();
  H = M5.Display.height();
  HAND_Y = H - CH - 8;
  MSG_Y = HAND_Y - 26;
  drawBtn = {stockX() - 6, MID_Y + CH + 44, CW + 16, 40};
  rng = Rng(((uint64_t)esp_random() << 32) | esp_random());
  page.setPsram(true);
  page.setColorDepth(8);
  page.createSprite(W, 900);
  Serial.println("\n=== Card Maker ===");
  loadSavedList();
  haveModel = loadRuleModel();
  if (!haveModel) Serial.println("no rule model: pio run -t upload_model");
  showMenu();
}

void loop() {
  M5.update();
  auto t = M5.Touch.getDetail();
  static char line[48];
  if (readSerialLine(line, sizeof line)) { serialCommand(line); return; }

  switch (screen) {
    case MENU:
      if (t.wasClicked() && inventBtn.hit(t.x, t.y)) invent();
      else if (t.wasClicked() && !saved.empty() && savedBtn.hit(t.x, t.y)) { savedPage = 0; showSaved(); }
      break;
    case RULES:
      if ((t.isFlicking() || t.isDragging()) && t.base_y < H - RULES_BTN) {
        viewY -= t.deltaY();
        pushRules();
      } else if (t.wasClicked()) {
        if (playBtn.hit(t.x, t.y)) {
          // After a finished match (End of hand > Rules > Play), start a fresh one.
          if (matchOver) { score[ME] = score[CPU] = 0; handNo = 0; matchOver = false; }
          startHand();
        }
        else if (anotherBtn.hit(t.x, t.y)) invent();
        else if (menuBtn.hit(t.x, t.y)) showMenu();
        else if (saveBtn.hit(t.x, t.y)) { saveRules(rules); showRules(); }
      }
      break;
    case PLAYING:
      if (t.wasClicked() && t.y < BAR_H) { showGameRules(); break; }
      if (st.to_move == CPU) { cpuTurn(); break; }
      if (!t.wasClicked()) break;
      if (pickingSuit) {
        for (int su = 0; su < 4; su++)
          if (suitRect(su).hit(t.x, t.y)) { mySuit(su); return; }
        break;
      }
      if (pickingTake) {
        for (size_t i = 0; i < takeOptions.size(); i++)
          if (takeRect(i).hit(t.x, t.y)) { myTake(i); return; }
        pickingTake = false;   // tapped elsewhere: cancel
        drawGame();
        break;
      }
      if (rules.family == SHED && drawBtn.hit(t.x, t.y)) { myDraw(); break; }
      if (rules.family == COLLECT && st.phase == 0) {
        if (stockRect.hit(t.x, t.y)) { myCollectDraw(0); break; }
        if (pileRect.hit(t.x, t.y)) { myCollectDraw(1); break; }
        break;
      }
      {
        // First tap picks a card, a second tap on it plays it: overlapped cards have
        // narrow touch strips, and this way a mis-tap costs nothing.
        int hit = -1;
        for (int i = (int)handRects.size() - 1; i >= 0; i--)
          if (handRects[i].hit(t.x, t.y)) { hit = i; break; }
        if (hit < 0) {
          if (selected >= 0) { selected = -1; message = "Your turn"; drawGame(); }
          break;
        }
        Card c = handCards[hit];
        if ((int)c == selected) { selected = -1; myCard(c); break; }
        std::vector<Move> moves;
        legal_moves(st, moves);
        if (!isLegal(c, moves)) { message = "You can't play the " + cardText(c); drawGame(); break; }
        selected = c;
        message = std::string(rules.family == COLLECT ? "Discard" : "Play") + " the " + cardText(c) +
                  "? Tap again";
        drawGame();
      }
      break;
    case GAME_RULES:
      if ((t.isFlicking() || t.isDragging()) && t.base_y < H - RULES_BTN) {
        viewY -= t.deltaY();
        pushRules();
      } else if (t.wasClicked()) {
        if (backGameBtn.hit(t.x, t.y)) backToGame();
        else if (saveGameBtn.hit(t.x, t.y)) { saveRules(rules); showGameRules(); }
        else if (quitBtn.hit(t.x, t.y)) { Serial.println("quit the game"); showMenu(); }
      }
      break;
    case HAND_OVER:
      if (t.wasClicked() && t.y < BAR_H) { showGameRules(); break; }
      if (t.wasClicked() && t.y >= HAND_Y) {
        if (t.x < W / 2) {
          if (matchOver) { score[ME] = score[CPU] = 0; handNo = 0; matchOver = false; }
          startHand();
        } else {
          showRules();
        }
      }
      break;
    case SAVED:
      if (!t.wasClicked()) break;
      if (backBtn.hit(t.x, t.y)) { showMenu(); break; }
      if (moreBtn.hit(t.x, t.y) && (int)saved.size() > ROWS) {
        savedPage = (savedPage + 1) % ((saved.size() + ROWS - 1) / ROWS);
        showSaved();
        break;
      }
      for (int i = 0; i < ROWS; i++) {
        int k = savedPage * ROWS + i;
        if (k >= (int)saved.size()) break;
        if (delRect(i).hit(t.x, t.y)) { deleteSaved(k); break; }
        if (rowRect(i).hit(t.x, t.y)) { openSaved(k); break; }
      }
      break;
    default:
      break;
  }
  delay(10);
}
