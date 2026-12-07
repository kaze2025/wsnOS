// @name 美团
// @color 0xffc300
// @icon 美
// @resident 1
//
// 美团外卖 · 手表小程序示例
//
// 商品点击加入购物车，底部显示件数与金额；结算后 toast 提示。
//
// 运行模型：@resident 1——界面在顶层建好，之后由框架的帧驱动留在运行集里。
// 这个应用没有随钟点变化的数据（购物车只随点击变），帧里没有要做的事；
// 「隐藏后台」后状态和点击回调都还在，点回来购物车原样。
//
// 圆表盘 466 × 466：内容宽度控制在 340 左右，避开圆角。

var dishes = [
  { name: '黄焖鸡米饭', price: 22 },
  { name: '麻辣香锅',   price: 38 },
  { name: '杨枝甘露',   price: 15 },
  { name: '小笼包',     price: 12 }
];

var cart = 0;
var total = 0;

var title = lv.label('老王家常菜', 72, 62);
lv.set_text_color(title, 0xf2f6ff);

var head = lv.label('月售 1200 · 评分 4.8 · 约 30 分钟', 76, 88);
lv.set_text_color(head, 0x8b98ad);

var cartLbl = lv.label('购物车 0 件 · ¥0', 76, 326);
lv.set_text_color(cartLbl, 0xffc300);

function makeAdd(d) {
  return function () {
    cart++;
    total += d.price;
    lv.set_text(cartLbl, '购物车 ' + cart + ' 件 · ¥' + total);
    sys.notify('已加入 ' + d.name);
  };
}

for (var i = 0; i < dishes.length; i++) {
  var d = dishes[i];
  var btn = lv.button(d.name + '    ¥' + d.price, 72, 116 + i * 52);
  lv.set_size(btn, 322, 46);
  lv.set_color(btn, 0x121b2c);
  lv.set_text_color(btn, 0xf2f6ff);
  lv.on(btn, 'click', makeAdd(d));
}

var checkout = lv.button('去结算', 153, 356);
lv.set_size(checkout, 160, 44);
lv.set_color(checkout, 0xffc300);
lv.set_text_color(checkout, 0x1a1300);
lv.on(checkout, 'click', function () {
  if (cart === 0) {
    sys.notify('购物车还是空的');
  } else {
    sys.notify('订单已提交 · ¥' + total + ' · 30 分钟送达');
  }
});

/* 后台期间的 lv.* 写操作被框架旁路，回前台先按当前状态把购物车补画一次。 */
sys.onShow(function () {
  lv.set_text(cartLbl, '购物车 ' + cart + ' 件 · ¥' + total);
});

/* 没有随时间推进的数据，这帧只是让框架知道本应用仍在运行。 */
sys.frame(function (dt) {}, 1000);
