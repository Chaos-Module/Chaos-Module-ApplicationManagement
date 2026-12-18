/* SPDX-License-Identifier: Apache-2.0 */
#include "../src/main.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned route, calls[20], slots, rows, statuses, top, navigation;
static int reverse, stale, revision = 1;
static uint32_t removal, bookmark, incomplete;
static char first[96];
static int32_t open_page(uint32_t owner, uint32_t page) {
  assert(owner == 3);
  route = page;
  return 0;
}
static void redraw(uint32_t owner) { assert(owner == 3); }
static int32_t service(uint32_t owner, uint32_t op, cube_applications_v1 *out,
                       uint32_t size) {
  assert(owner == 3 && out == &list && size == sizeof(list) && op < 20);
  calls[op]++;
  if (op == CUBE_APP_LIST || op == CUBE_APP_SYSTEM) {
    out->version = 1;
    out->status = removal;
    out->succeeded[0] = out->succeeded[1] = 0;
    out->failed[0] = out->failed[1] = 0;
    if (removal & CUBE_APP_REMOVAL_RESULT) {
      out->succeeded[1] = 1u << 31;
      out->failed[0] = 1;
      removal = 0;
    }
    out->revision[0] = revision;
    out->total = 18;
    out->count = op == CUBE_APP_LIST ? 18 : 7;
    for (uint32_t i = 0; i < out->count; i++) {
      unsigned index = reverse ? 17 - i : i;
      cube_application_v1 *e = out->entries + i;
      snprintf(e->package, sizeof(e->package), "com.demo.app%u", index);
      snprintf(e->name, sizeof(e->name), "App %u", index);
      e->flags = index == 1   ? CUBE_APP_LOCKED
                 : index == 2 ? CUBE_APP_EXCLUDED
                              : 0;
    }
  } else if (op == CUBE_APP_SIZE)
    out->entries[view.pos].bytes = 1572864;
  else if (op == CUBE_APP_CONFIRM && stale)
    return -116;
  else if (op == CUBE_APP_UNINSTALL)
    return 1;
  else if (op == CUBE_APP_SHOW || op == CUBE_APP_HIDE)
    out->status = incomplete ? CUBE_APP_INCOMPLETE : 0;
  return 0;
}
static uint32_t row(uint32_t parent, const char *a, const char *b, uint32_t id,
                    uint32_t f) {
  (void)id;
  (void)f;
  assert(parent == 8 && a && *a);
  if (!strcmp(a, "应用大小"))
    assert(!strcmp(b, "1.5 MB"));
  if (!rows)
    snprintf(first, sizeof(first), "%s", a);
  slots++;
  rows++;
  return 1;
}
static int32_t status(uint32_t owner, const cube_status_card_v1 *c) {
  assert(owner == 3 && c->open >= INSPECT);
  if (view.page == BATCH)
    assert(!c->left_action && !c->right_action);
  if (view.readonly)
    assert(!c->left_action && !c->right_action && !strcmp(c->right, "只读"));
  if (!view.readonly && view.page == ROOT && c->open == INSPECT)
    assert(c->left_action == VIS && c->right_action == EXCLUDE);
  slots += 3;
  statuses++;
  return 0;
}
static int32_t buttons(uint32_t owner, const char *a, uint32_t x, const char *b,
                       uint32_t y, uint32_t active) {
  (void)x;
  (void)y;
  assert(owner == 3 && a && b && active <= 3);
  slots += 2;
  return 0;
}
static int32_t brand(uint32_t o, const char *a, const char *b) {
  (void)o;
  (void)a;
  (void)b;
  assert(0);
  return -1;
}
static int32_t layout(uint32_t owner, int32_t x, uint32_t gap) {
  assert(owner == 3 && x == 0);
  top = gap;
  return 0;
}
static int32_t nav(uint32_t owner, uint32_t mode) {
  assert(owner == 3);
  navigation = mode;
  return 0;
}
static int32_t identify(uint32_t owner, uint32_t low, uint32_t high,
                        uint32_t offset) {
  assert(owner == 3 && low == view.page + 1 && high == 0);
  bookmark = offset;
  return 0;
}
static cube_cards_ui_v1 ui;
static void draw(uint32_t page) {
  slots = rows = statuses = navigation = 0;
  assert(!render(page, (const void *)&ui));
  assert(slots <= 32);
}
int main(void) {
  cube_applications_host h = {.applications = service};
  cube_host_v1 *prefix = (void *)&h;
  *prefix = (cube_host_v1){.owner = 3,
                           .size = sizeof(h) - 1,
                           .abi = 1,
                           .open_page = open_page,
                           .redraw = redraw};
  assert(activate(prefix) == -71);
  prefix->size++;
  assert(!activate(prefix));
  cube_page_layout_ui_v1 *v = (void *)&ui;
  v->file.file.directory.ui = (cube_ui_v1){sizeof(ui), 1, 3, 8, row};
  v->configure_page = layout;
  v->file.navigate = nav;
  cube_list_ui_v1 *reading = (void *)&ui;
  reading->identify_list = identify;
  ui.status_card = status;
  ui.styled_pair = buttons;
  ui.edition = brand;
  draw(ROOT);
  assert(statuses == 7 && top == 13);
  assert(!event(ROOT, VIS) && calls[CUBE_APP_HIDE] == 1);
  draw(ROOT);
  assert(!bookmark);
  incomplete = 1;
  assert(!event(ROOT, VIS));
  draw(ROOT);
  assert(bookmark == 1 && !strcmp(first, "部分更改需重启后生效"));
  draw(ROOT);
  assert(bookmark == 1 && !strcmp(first, "部分更改需重启后生效"));
  incomplete = 0;
  assert(event(ROOT, VIS + 1) == -13 && event(ROOT, VIS + 10) == -22);
  assert(!event(ROOT, EXCLUDE + 2) && calls[CUBE_APP_INCLUDE] == 1);
  assert(!event(ROOT, BATCH_PAGE) && route == BATCH);
  draw(BATCH);
  assert(statuses == 7);
  assert(event(BATCH, INSPECT + 1) == -22 && !choices.chosen);
  assert(event(BATCH, INSPECT + 2) == -22 && !choices.chosen);
  assert(view.displayed == 0x1f9);
  uint32_t batch_start = bookmark;
  assert(!event(BATCH, INSPECT));
  draw(BATCH);
  assert(bookmark == batch_start && !event(BATCH, NEXT));
  draw(BATCH);
  assert(bookmark != batch_start);
  assert(event(BATCH, INSPECT + 7) == -22);
  assert(!event(BATCH, INSPECT + 9) && choices.chosen == 513);
  assert(!event(BATCH, SELECT_ALL) && app_select(&choices, COUNT, 0) == 16);
  assert(!event(BATCH, HIDE) && list.selected[0] == 0x3fff9);
  revision++;
  draw(BATCH);
  assert(!choices.chosen);
  assert(!event(BATCH, INSPECT + 9) && !event(BATCH, DELETE) &&
         route == CONFIRM);
  stale = 1;
  draw(CONFIRM);
  assert(navigation == 1 && event(CONFIRM, 30) == -13);
  stale = 0;
  draw(ROOT);
  assert(choices.first == 0);
  assert(!event(ROOT, NEXT));
  draw(ROOT);
  assert(!event(ROOT, INSPECT + 7) && route == DETAIL);
  reverse = 1;
  revision++;
  draw(DETAIL);
  assert(top == 0 && view.pos == 10);
  assert(!event(DETAIL, DELETE));
  draw(CONFIRM);
  assert(event(CONFIRM, 2) == -13 && !event(CONFIRM, 30) &&
         event(CONFIRM, 30) == -13);
  removal = CUBE_APP_REMOVING;
  draw(CONFIRM);
  assert(!navigation && !strcmp(first, "系统正在卸载"));
  removal = CUBE_APP_REMOVAL_RESULT;
  draw(CONFIRM);
  assert(!strcmp(first, "已卸载 1，未确认 1"));
  draw(CONFIRM);
  assert(!strcmp(first, "已卸载 1，未确认 1"));
  assert(event(CONFIRM, 30) == -13 && !event(CONFIRM, RETURN_LIST));
  draw(CONFIRM);
  assert(navigation == 2 && calls[CUBE_APP_UNINSTALL] == 1);
  removal = CUBE_APP_CLEANUP_FAILED | CUBE_APP_REMOVAL_RESULT;
  draw(ROOT);
  assert(!strcmp(first, "卸载状态待核对，请刷新"));
  assert(!event(ROOT, SYSTEM_PAGE));
  draw(SYSTEM);
  assert(!event(SYSTEM, NEXT));
  draw(SYSTEM);
  assert(list.offset == 7);
  removal = CUBE_APP_READONLY | CUBE_APP_TRUNCATED;
  draw(ROOT);
  assert(!strcmp(first, "只读模式") && statuses == 7);
  assert(event(ROOT, MODE) == -13 && event(ROOT, VIS + 7) == -13);
  assert(event(ROOT, BATCH_PAGE) == -13);
  assert(!event(ROOT, SYSTEM_PAGE) && route == SYSTEM);
  removal = CUBE_APP_READONLY | CUBE_APP_INVALID_HIDDEN;
  draw(ROOT);
  assert(!strcmp(readonly_reason(), "隐藏清单异常，列表可能不完整"));
  assert(!event(ROOT, INSPECT + choices.first) && route == DETAIL);
  draw(DETAIL);
  assert(rows == 4 && event(DETAIL, DELETE) == -13 &&
         event(DETAIL, LAUNCH) == -13);
  removal = 0;
  draw(ROOT);
  assert(!view.readonly && !event(ROOT, RETRY));
  assert(!deactivate() && !host && calls[CUBE_APP_DETACH] == 1 && !list.count);
  puts("application page contract passed");
}
