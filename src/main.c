/* SPDX-License-Identifier: Apache-2.0 */
#include "cube_applications.h"
#include "cube_cards.h"

typedef struct {
  uint32_t revision[8];
  uint64_t available, chosen;
  uint32_t count, first, batch_first;
} selection;
_Static_assert(sizeof(selection) == 64, "selection ABI");
extern int32_t app_refresh(selection *, const uint32_t *, const uint32_t *,
                           uint32_t);
extern int32_t app_select(selection *, uint32_t, uint32_t);
enum {
  COUNT,
  AVAILABLE,
  TOGGLE,
  ALL,
  CLEAR,
  TURN,
  FIRST,
  END,
  CHOSEN,
  ELIGIBLE,
  BATCH_TURN,
  BATCH_FIRST,
  BATCH_END,
  BATCH_ITEM
};
enum { ROOT, BATCH, DETAIL, CONFIRM, SYSTEM };
enum {
  BATCH_PAGE = 1,
  MODE,
  APPLY,
  SELECT_ALL,
  HIDE,
  SHOW,
  DELETE,
  VISIBILITY,
  EXCLUSION,
  LAUNCH,
  PREVIOUS,
  NEXT,
  SYSTEM_PAGE,
  RETRY,
  RETURN_LIST,
  INSPECT = 100,
  VIS = 200,
  EXCLUDE = 300
};
static const cube_host_v1 *host;
static const cube_applications_host *api;
static cube_applications_v1 list;
static selection choices;
static struct {
  uint32_t page, pos, ready, pending, receipt, redirect, system_offset;
  uint32_t readonly, position[SYSTEM + 1];
  uint64_t displayed;
  char package[44], result[96];
  const char *notice, *shown;
} view;

static void wipe(void *memory, size_t n) {
  volatile uint8_t *bytes = memory;
  while (n--)
    *bytes++ = 0;
}
static int call(uint32_t op) {
  return api->applications(host->owner, op, &list, sizeof(list));
}
static int32_t activate(const cube_host_v1 *h) {
  api = cube_applications(h);
  if (!api || !h->redraw || !h->open_page)
    return -71;
  host = h;
  wipe(&view, sizeof(view));
  wipe(&choices, sizeof(choices));
  int rc = call(CUBE_APP_ATTACH);
  if (rc)
    host = NULL;
  return rc;
}
static int32_t deactivate(void) {
  if (!host)
    return 0;
  int rc = call(CUBE_APP_DETACH);
  if (!rc) {
    host = NULL;
    api = NULL;
    wipe(&view, sizeof(view));
    wipe(&list, sizeof(list));
    wipe(&choices, sizeof(choices));
  }
  return rc;
}
static const char *title(uint32_t page) {
  switch (page) {
  case ROOT:
    return "应用管理";
  case BATCH:
    return "批量操作";
  case DETAIL:
    return "应用详情";
  case CONFIRM:
    return "卸载应用";
  case SYSTEM:
    return "系统应用";
  default:
    return NULL;
  }
}
static const char *error(int rc) {
  switch (rc) {
  case -116:
    return "应用列表已更新，请重新选择";
  case -74:
    return "无法验证应用数据，请刷新";
  case -75:
    return "清单超过容量，未修改";
  case -11:
    return "正在读取，请稍后重试";
  case -13:
    return "此应用受保护";
  case -2:
    return "应用未注册，请重启后重试";
  case -16:
    return "应用管理忙，请稍后重试";
  case -12:
    return "内存不足，请稍后重试";
  case -28:
    return "剩余空间不足";
  case -115:
    return "系统正在卸载，请稍后刷新";
  case -30:
    return "清单只读，未修改";
  default:
    return "操作失败，请稍后重试";
  }
}
// Only use this formatter with static, bounded phrases and decimal numbers.
static char *append(char *p, const char *s) {
  while (*s)
    *p++ = *s++;
  *p = 0;
  return p;
}
static char *number(char *p, uint32_t n) {
  return p + cube_format_u32((uint8_t *)p, n);
}
static const char *size_text(char *s, uint32_t n) {
  uint32_t unit = n >= 1048576 ? 1048576 : n >= 1024 ? 1024 : 1;
  char *end = number(s, n / unit);
  if (unit > 1) {
    uint32_t fraction = (n % unit) * 10 / unit;
    if (fraction)
      end = number(append(end, "."), fraction);
  }
  append(end, unit == 1048576 ? " MB" : unit == 1024 ? " KB" : " B");
  return s;
}
static void choose(uint64_t bits) {
  list.selected[0] = (uint32_t)bits;
  list.selected[1] = (uint32_t)(bits >> 32);
}
static uint32_t count_bits(uint32_t x) {
  uint32_t n = 0;
  for (; x; x &= x - 1)
    n++;
  return n;
}
static void removal_result(void) {
  if (list.status & CUBE_APP_CLEANUP_FAILED) {
    view.notice = "卸载状态待核对，请刷新";
  } else if (list.status & CUBE_APP_REMOVAL_RESULT) {
    uint32_t done =
        count_bits(list.succeeded[0]) + count_bits(list.succeeded[1]);
    uint32_t unknown = count_bits(list.failed[0]) + count_bits(list.failed[1]);
    char *p = number(append(view.result, "已卸载 "), done);
    if (unknown)
      number(append(p, "，未确认 "), unknown);
    view.notice = view.result;
  } else if (list.status & CUBE_APP_REMOVING) {
    view.notice = "系统正在卸载";
  }
}
static int query(uint32_t page) {
  list.offset = page == SYSTEM ? view.system_offset : 0;
  int rc = call(page == SYSTEM ? CUBE_APP_SYSTEM : CUBE_APP_LIST);
  if (rc < 0)
    return rc;
  if (list.version != 1 || list.count > CUBE_APP_LIMIT)
    return -74;
  view.readonly = list.status & CUBE_APP_READONLY ? list.status : 0;
  if (page == SYSTEM)
    return 0;
  removal_result();
  uint32_t flags[CUBE_APP_LIMIT];
  for (uint32_t i = 0; i < list.count; i++)
    flags[i] = list.entries[i].flags;
  return app_refresh(&choices, list.revision, flags, list.count);
}
static int current(void) {
  for (uint32_t i = 0; i < list.count; i++) {
    unsigned k = 0;
    while (k < sizeof(view.package) &&
           view.package[k] == list.entries[i].package[k]) {
      if (!view.package[k]) {
        view.pos = i;
        return 1;
      }
      k++;
    }
  }
  return 0;
}
static void report(int rc, uint32_t op) {
  if (rc < 0) {
    view.notice = error(rc);
    return;
  }
  uint32_t failed = count_bits(list.failed[0]) + count_bits(list.failed[1]);
  if (failed || op == CUBE_APP_UNINSTALL || op == CUBE_APP_REAPPLY) {
    char *p = append(view.result, op == CUBE_APP_UNINSTALL ? "已提交卸载"
                                  : op == CUBE_APP_REAPPLY ? "已重新应用"
                                                           : "已处理");
    p = number(p, (uint32_t)rc);
    if (failed)
      number(append(p, "，失败"), failed);
    view.notice = view.result;
  }
  if (list.status & CUBE_APP_INCOMPLETE)
    view.notice = "部分更改需重启后生效";
}
static int change(uint32_t op, uint64_t selected) {
  choose(selected);
  int rc = call(op);
  report(rc, op);
  host->redraw(host->owner);
  return 0;
}
static void info(const cube_ui_v1 *u, const char *text) {
  u->row(u->parent, text, NULL, 0, CUBE_ROW_INFO);
}
static void notice(const cube_ui_v1 *u) {
  if (view.notice)
    info(u, view.notice);
}
static int pair(const cube_ui_v1 *u, const char *a, uint32_t id, const char *b,
                uint32_t id2, uint32_t tone) {
  return cube_cards(u)->styled_pair(u->owner, a, id, b, id2, tone);
}
static const char *readonly_reason(void) {
  if (view.readonly & CUBE_APP_INVALID_ACTIVE)
    return "主清单异常，仅显示可核实的应用";
  if (view.readonly & CUBE_APP_INVALID_HIDDEN)
    return "隐藏清单异常，列表可能不完整";
  if (view.readonly & CUBE_APP_INVALID_ROW)
    return "部分应用记录格式不兼容";
  if (view.readonly & CUBE_APP_TRUNCATED)
    return "仅显示前64个应用";
  if (view.readonly & CUBE_APP_DUPLICATE)
    return "重复包名已合并显示";
  if (view.readonly & CUBE_APP_OVERSIZE)
    return "应用清单超过64 KB";
  return "隐藏或排除配置异常";
}
static int contents(const cube_ui_v1 *u, int batch) {
  int filtered = batch && !view.readonly;
  unsigned start = app_select(&choices, filtered ? BATCH_FIRST : FIRST, 0),
           end = app_select(&choices, filtered ? BATCH_END : END, 0);
  unsigned total =
      filtered ? (unsigned)app_select(&choices, AVAILABLE, 0) : list.count;
  view.displayed = 0;
  notice(u);
  if (view.readonly) {
    u->row(u->parent, "只读模式", readonly_reason(), 0, CUBE_ROW_INFO);
    u->row(u->parent, "刷新列表", NULL, RETRY, CUBE_ROW_PRIMARY);
  } else if (batch) {
    char summary[36];
    uint32_t n = app_select(&choices, COUNT, 0);
    if (!total) {
      info(u, "暂无可批量操作的应用");
      return 0;
    }
    number(append(number(append(summary, "已选 "), n), " / "), total);
    info(u, summary);
    if (pair(u, n && n == total ? "取消全选" : "全选", SELECT_ALL, "隐藏选中",
             HIDE, CUBE_RIGHT_ACTIVE) ||
        pair(u, "显示选中", SHOW, "删除选中", DELETE, 0))
      return -12;
  } else {
    u->row(u->parent, "批量操作->", NULL, BATCH_PAGE, CUBE_ROW_LINK);
    u->row(u->parent, "深度隐藏", NULL, MODE,
           CUBE_ROW_SWITCH | (list.deep ? CUBE_ROW_CHECKED : 0));
    u->row(u->parent, "重新应用隐藏", NULL, APPLY, CUBE_ROW_PRIMARY);
  }
  u->row(u->parent, "应用列表", NULL, 0, CUBE_ROW_INFO | CUBE_ROW_HEADING);
  if (!list.count)
    info(u, view.readonly ? "暂无可核实的应用" : "暂无已安装的应用");
  for (unsigned pos = start; pos < end; pos++) {
    unsigned i =
        filtered ? (unsigned)app_select(&choices, BATCH_ITEM, pos) : pos;
    if (i >= list.count)
      return -74;
    view.displayed |= UINT64_C(1) << i;
    cube_application_v1 *e = &list.entries[i];
    int hidden = e->flags & CUBE_APP_HIDDEN,
        excluded = e->flags & CUBE_APP_EXCLUDED;
    int locked =
        view.readonly || (e->flags & (CUBE_APP_LOCKED | CUBE_APP_NATIVE));
    int selected = batch && app_select(&choices, CHOSEN, i);
    cube_status_card_v1 c = {e->name,
                             e->package,
                             hidden ? "已隐藏" : "显示中",
                             view.readonly ? "只读"
                             : locked      ? "受保护"
                             : excluded    ? "已排除"
                                           : "未排除",
                             INSPECT + i,
                             batch || locked ? 0 : VIS + i,
                             batch || locked ? 0 : EXCLUDE + i,
                             (!hidden ? CUBE_LEFT_ACTIVE : 0) |
                                 (excluded ? CUBE_RIGHT_ACTIVE : 0) |
                                 (selected ? CUBE_CARD_SELECTED : 0)};
    if (cube_cards(u)->status_card(u->owner, &c))
      return -12;
  }
  if ((start || end < total) && pair(u, "上一页", start ? PREVIOUS : 0,
                                     "下一页", end < total ? NEXT : 0, 0))
    return -12;
  if (!batch)
    u->row(u->parent, "系统应用", "仅查看", SYSTEM_PAGE, CUBE_ROW_LINK);
  return 0;
}
static int details(const cube_ui_v1 *u) {
  notice(u);
  if (!current()) {
    view.ready = 0;
    info(u, "此应用已不在列表中");
    return 0;
  }
  cube_application_v1 *e = &list.entries[view.pos];
  choose(UINT64_C(1) << view.pos);
  int rc = call(CUBE_APP_SIZE);
  char size[28];
  uint32_t f = CUBE_ROW_INFO | CUBE_ROW_AFTER(6);
  u->row(u->parent, e->name, e->package, 0, f);
  u->row(u->parent, "应用大小",
         rc == -11 ? "正在计算"
         : rc < 0  ? "暂时不可用"
                   : size_text(size, e->bytes),
         0, f);
  u->row(u->parent, "应用版本号", e->version[0] ? e->version : "未知", 0, f);
  if (view.readonly) {
    u->row(u->parent, "只读模式", readonly_reason(), 0, CUBE_ROW_INFO);
    return 0;
  }
  int locked = e->flags & (CUBE_APP_LOCKED | CUBE_APP_NATIVE);
  if (!locked &&
      pair(u, e->flags & CUBE_APP_HIDDEN ? "显示应用" : "隐藏应用", VISIBILITY,
           e->flags & CUBE_APP_EXCLUDED ? "取消排除" : "加入排除", EXCLUSION,
           CUBE_LEFT_ACTIVE))
    return -12;
  u->row(u->parent, "打开应用", NULL, LAUNCH,
         CUBE_ROW_PRIMARY | CUBE_ROW_AFTER(6));
  if (!locked)
    u->row(u->parent, "卸载应用", NULL, DELETE, CUBE_ROW_LINK);
  else
    info(u, "此应用受保护");
  return 0;
}
static int system_apps(const cube_ui_v1 *u) {
  if (!list.count)
    info(u, "暂无系统应用");
  for (unsigned i = 0; i < list.count && i < 7; i++) {
    cube_application_v1 *e = &list.entries[i];
    u->row(u->parent, e->name, e->package, 0, CUBE_ROW_INFO);
  }
  if (view.system_offset || list.total > 7)
    return pair(u, "上一页", view.system_offset ? PREVIOUS : 0, "下一页",
                view.system_offset + 7 < list.total ? NEXT : 0, 0);
  return 0;
}
static int32_t render(uint32_t page, const cube_ui_v1 *u) {
  if (!host || !cube_cards(u) || u->owner != host->owner || page > SYSTEM)
    return -71;
  const cube_file_tools_ui_v1 *nav = (const void *)u;
  if (page == CONFIRM) {
    if (view.pending) {
      int rc = call(CUBE_APP_CONFIRM);
      if (!rc)
        return 0;
      view.notice = error(rc);
      view.pending = 0;
    }
    // Reuse the confirmation route so a result cannot be scrolled off the
    // screen by the previous list bookmark. Only the host can confirm.
    if (view.receipt) {
      int rc = query(ROOT);
      info(u, rc < 0        ? error(rc)
              : view.notice ? view.notice
                            : "卸载状态待核对");
      u->row(u->parent, "返回列表", NULL, RETURN_LIST, CUBE_ROW_PRIMARY);
      return 0;
    }
    unsigned mode = view.redirect ? 2 : 1;
    view.redirect = 0;
    return nav->navigate ? nav->navigate(u->owner, mode) : -71;
  }
  if (cube_layout(u, u->owner, 0, page == ROOT || page == BATCH ? 13 : 0))
    return -22;
  if (view.page != page)
    view.notice = view.shown = NULL;
  view.page = page;
  view.pending = view.receipt = view.redirect = view.ready = 0;
  int rc = query(page);
  // A new warning must be visible even after a tap at the end of the list.
  // Keep its bookmark during asynchronous detail-size redraws. Ordinary
  // selection changes keep the current scroll position.
  const cube_list_ui_v1 *reading = (const void *)u;
  if (rc < 0 || (view.notice && view.notice != view.shown))
    view.position[page]++;
  view.shown = view.notice;
  if (!reading->identify_list ||
      reading->identify_list(u->owner, page + 1, 0, view.position[page]))
    return -71;
  if (rc < 0) {
    u->row(u->parent, "无法读取应用列表", error(rc), RETRY, CUBE_ROW_LINK);
    return 0;
  }
  view.ready = 1;
  switch (page) {
  case ROOT:
  case BATCH:
    return contents(u, page == BATCH);
  case DETAIL:
    return details(u);
  default:
    return system_apps(u);
  }
}
static int32_t event(uint32_t page, uint32_t action) {
  if (!host)
    return -13;
  if (page == CONFIRM) {
    if (view.receipt && action == RETURN_LIST) {
      view.notice = NULL;
      view.receipt = 0;
      view.redirect = 1;
      host->redraw(host->owner);
      return 0;
    }
    if (!view.pending || action != CUBE_APP_APPROVE_ACTION)
      return -13;
    view.pending = 0;
    int rc = call(CUBE_APP_UNINSTALL);
    report(rc, CUBE_APP_UNINSTALL);
    view.receipt = rc > 0;
    host->redraw(host->owner);
    return 0;
  }
  if (view.page != page || view.pending)
    return -13;
  view.notice = view.shown = NULL;
  if (action == RETRY)
    goto redraw;
  if (!view.ready)
    return -13;
  if (page == SYSTEM) {
    if (action == NEXT && view.system_offset + 7 < list.total)
      view.system_offset += 7;
    else if (action == PREVIOUS && view.system_offset >= 7)
      view.system_offset -= 7;
    else
      return -22;
    view.position[SYSTEM]++;
    goto redraw;
  }
  if (view.readonly &&
      (page == DETAIL ||
       (action != PREVIOUS && action != NEXT && action != SYSTEM_PAGE &&
        action / 100 != 1)))
    return -13;
  int group_action = 0;
  if (page == ROOT || page == BATCH) {
    if (action == PREVIOUS || action == NEXT) {
      app_select(&choices, page == BATCH && !view.readonly ? BATCH_TURN : TURN,
                 action == NEXT);
      view.position[page]++;
      goto redraw;
    }
    unsigned group = action / 100, i = action % 100;
    if (group) {
      if (i >= list.count || !(view.displayed & (UINT64_C(1) << i)))
        return -22;
      if (page == BATCH && !view.readonly) {
        if (group != 1)
          return -22;
        if (!app_select(&choices, TOGGLE, i))
          view.notice = "已排除或受保护，无法选择";
        goto redraw;
      }
      if (group == 1) {
        view.position[DETAIL]++;
        for (unsigned k = 0; k < sizeof(view.package); k++)
          view.package[k] = list.entries[i].package[k];
        return host->open_page(host->owner, DETAIL);
      }
      if (group != 2 && group != 3)
        return -22;
      view.pos = i;
      group_action = 1;
      action = group == 2 ? VISIBILITY : EXCLUSION;
    }
  }
  if (page == ROOT) {
    if (action == BATCH_PAGE) {
      app_select(&choices, CLEAR, 0);
      view.position[BATCH]++;
      return host->open_page(host->owner, BATCH);
    }
    if (action == SYSTEM_PAGE) {
      view.system_offset = 0;
      view.position[SYSTEM]++;
      return host->open_page(host->owner, SYSTEM);
    }
    if (action == MODE)
      return change(list.deep ? CUBE_APP_NORMAL : CUBE_APP_DEEP, 0);
    if (action == APPLY)
      return change(CUBE_APP_REAPPLY, 0);
    if (!group_action)
      return -22;
  }
  uint64_t mask;
  if (page == BATCH) {
    if (action == SELECT_ALL) {
      app_select(&choices, ALL, 0);
      goto redraw;
    }
    mask = choices.chosen;
    if (!mask) {
      view.notice = "请先选择应用";
      goto redraw;
    }
    if (action == HIDE || action == SHOW)
      return change(action == HIDE ? CUBE_APP_HIDE : CUBE_APP_SHOW, mask);
  } else {
    if (view.pos >= list.count || (page == DETAIL && !current()))
      return -116;
    mask = UINT64_C(1) << view.pos;
    uint32_t flags = list.entries[view.pos].flags;
    if (action == LAUNCH && page == DETAIL)
      return change(CUBE_APP_OPEN, mask);
    if (flags & (CUBE_APP_LOCKED | CUBE_APP_NATIVE))
      return -13;
    if (action == VISIBILITY)
      return change(flags & CUBE_APP_HIDDEN ? CUBE_APP_SHOW : CUBE_APP_HIDE,
                    mask);
    if (action == EXCLUSION)
      return change(flags & CUBE_APP_EXCLUDED ? CUBE_APP_INCLUDE
                                              : CUBE_APP_EXCLUDE,
                    mask);
  }
  if (action != DELETE || (page != BATCH && page != DETAIL))
    return -22;
  choose(mask);
  view.pending = 1;
  int rc = host->open_page(host->owner, CONFIRM);
  if (rc)
    view.pending = 0;
  return rc;
redraw:
  host->redraw(host->owner);
  return 0;
}
const cube_plugin_v1 cube_plugin = {.size = sizeof(cube_plugin_v1),
                                    .magic = CUBE_DESCRIPTOR_MAGIC,
                                    .abi = CUBE_ABI_V1,
                                    .id = "application_management",
                                    .page_count = SYSTEM + 1,
                                    .activate = activate,
                                    .deactivate = deactivate,
                                    .title = title,
                                    .render = render,
                                    .event = event};
