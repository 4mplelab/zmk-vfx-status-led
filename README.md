# zmk-vfx-status-led

**ZMK のキーボードの RGB の LED 1 つで、電池残量・接続状態・レイヤー・充電中を知らせるモジュールです。**

色・区切り・明るさ・表示時間は、FW を書き換えずに 4mple Keeb Studio（ZMK Studio の独自サブシステム `keeb__status_led`）から変えられます。

[zmk-rgbled-widget](https://github.com/caksoylar/zmk-rgbled-widget) と
[zmk-feature-charge-indicator](https://github.com/4mplelab/zmk-feature-charge-indicator) の代わりに使います。一緒には使わないでください。

> [!NOTE]
> LED の色・明るさなどを Studio から変えるには、cormoran 氏の ZMK フォーク（custom Studio protocol）が必要です。

---

## 💡 何を出すか

| いつ | 出すもの |
|---|---|
| 起動したとき | 電池残量 → 接続状態（右手・左手それぞれ自分の分） |
| 接続先を変えたとき（セントラル）／左右がつながった・切れたとき（ペリフェラル） | 接続状態 |
| 使っている間に残量が「危険」以下になったとき | 危険の色で点滅（回数・長さ、何分ごとにくり返すかを変えられる） |
| 充電中 | ずっと点けておく（残量で色を変える／決まった 1 色／消す） |
| レイヤー | レイヤーごとの色で：そのレイヤーの間ずっと点ける／切り替えたときに少しだけ点ける／番号の回数だけ点滅（表示時間も変えられる）。レイヤーを持つのはセントラルだけなので、ペリフェラルにも出すときはセントラルが番号を送る（`LAYER_PERIPHERAL`） |
| Caps Lock がオン／Studio のロック解除中（セントラル） | 決めた色でずっと点ける（なしで出さない） |
| 充電が終わったとき（`CHARGE_EXTERNAL` のボード） | 決めた色でずっと点ける |
| キー `&sled` を押したとき | 電池残量・接続状態（左右とも） |
| Studio から頼まれたとき | 電池残量・接続状態・充電中の色を 1 回（左右とも。色を確かめるため） |

- 知らせは順番に 1 つずつ出し、終わるといつもの色に戻ります。いつもの色は、Studio のロック解除中 → Caps Lock → 充電中 → 充電完了 → レイヤー → 消灯 の順で、最初に当てはまるもの（色が「なし」のものは飛ばす）
- 眠るときは消えます。操作しない間（idle）はレイヤーの色を消します
- 自分のスレッドは持たず、システムのワークキューで順番に進めます（RAM を食わないため）
- LED は LED API（`led_set_brightness`）で点けます。`gpio-leds` なら 8 色（オンオフ）、`pwm-leds` なら明るさと色の混ぜ合わせ（オレンジなど）ができます

---

## 🚀 使い方

1. `config/west.yml` に追加します

```yaml
    - name: zmk-vfx-status-led
      remote: 4mplelab   # url-base: https://github.com/4mplelab
      revision: main
```
2. devicetree で LED の 3 色に別名を付けます。`pwm-leds` の例（XIAO nRF52840 の LED、Low で点灯）：

```dts
/ {
    status_leds {
        compatible = "pwm-leds";
        status_led_red: status_led_red { pwms = <&pwm1 0 PWM_USEC(1000) PWM_POLARITY_INVERTED>; };
        status_led_green: status_led_green { pwms = <&pwm1 1 PWM_USEC(1000) PWM_POLARITY_INVERTED>; };
        status_led_blue: status_led_blue { pwms = <&pwm1 2 PWM_USEC(1000) PWM_POLARITY_INVERTED>; };
    };
    aliases {
        led-red = &status_led_red;
        led-green = &status_led_green;
        led-blue = &status_led_blue;
    };
};
```

`gpio-leds` のままなら、`aliases` だけでかまいません（`led-red = &led0;` など）。

3. 充電中を出すなら、充電 IC の STAT ピンを `chg_stat` として書きます（charge-indicator と同じ書き方。Low で充電中）。
   充電 IC を I2C などで読むボードは、代わりに `CONFIG_ZMK_VFX_STATUS_LED_CHARGE_EXTERNAL=y` にして、ボードのコードから `zmk_vfx_status_led_set_charging(true / false)` を呼びます

```dts
chg_stat: chg_stat {
    compatible = "custom,chg-stat";
    gpios = <&gpio0 17 GPIO_ACTIVE_LOW>;
    status = "okay";
};
```

4. 左右分割なら、右手（セントラル）で変えた値を左手に送ります。両方の半分で次を有効にします（ZMK の split relay。1 回の大きさは約 160 バイト）

```conf
CONFIG_ZMK_SPLIT_RELAY_EVENT=y
CONFIG_ZMK_SPLIT_RELAY_EVENT_DATA_LEN=255
```

左手はつながったときに右手に値を聞き、受け取った値を自分でも保存します。

---

## ⌨️ キーで出す（&sled）

キーマップで読み込みます。Studio から割り当てる場合も、読み込みだけは必要です。

```dts
#include <behaviors/vfx_status_led.dtsi>
#include <dt-bindings/zmk/vfx_status_led.h>
// &sled SLED_BATTERY / &sled SLED_CONNECTION / &sled SLED_BOTH
```

Caps Lock を出すには、セントラルで `CONFIG_ZMK_HID_INDICATORS=y` にします。
充電が終わったことを出すボードは、`zmk_vfx_status_led_set_charge_full(true / false)` を呼びます。

---

## ⚙️ 設定

Kconfig は初期値です。変えた値は settings の `sled/cfg` に保存されます（初期値に戻すと消えます）。
Studio の `keeb__status_led` は、Get・Set（すぐ反映、persist で保存）・Reset（初期値に）・Save・Discard・Preview（1 回出す）を受け付け、いつも「今の値・初期値・できること（PWM か、充電中が分かるか、レイヤー数）・保存していない変更があるか」を返します（`proto/keeb/status_led/status_led.proto`）。

| Kconfig（`CONFIG_ZMK_VFX_STATUS_LED_…`） | 既定 | 内容 |
|---|---|---|
| `BRIGHTNESS` / `STEADY_BRIGHTNESS` | 100 / 30 | 明るさ（%、pwm-leds のとき）：知らせるとき／ずっと点けるとき |
| `CONN_PROFILE_BLINKS` | n | BLE のとき、接続先の番号の回数だけ点滅 |
| `CAPS_COLOR` / `STUDIO_COLOR` / `CHARGE_FULL_COLOR` | なし / なし / 緑 | Caps Lock・Studio ロック解除中・充電完了の色 |
| `BATTERY_HIGH` / `_LOW` / `_CRITICAL` | 80 / 20 / 5 | 残量の区切り（%） |
| `BATTERY_COLOR_HIGH` / `_MEDIUM` / `_LOW` / `_CRITICAL` | 緑 / 黄 / 赤 / 赤 | 色（0xRRGGBB） |
| `CONN_COLOR_CONNECTED` / `_ADVERTISING` / `_DISCONNECTED` / `_USB` | 青 / 黄 / 赤 / シアン | 接続状態の色 |
| `CONN_SHOW_USB` | n | USB に出しているときは USB の色にする |
| `CHARGE_MODE` | 1 | 充電中：0 消す、1 残量で色、2 決まった色 |
| `CHARGE_COLOR` | 赤 | 2 のときの色 |
| `CHARGE_HIGH` / `_LOW` / `_CRITICAL` | 80 / 20 / 5 | 1 のときの区切り |
| `CHARGE_COLOR_HIGH` / `_MEDIUM` / `_LOW` / `_CRITICAL` | 緑 / 黄 / 赤 / マゼンタ | 1 のときの色 |
| `CHARGE_EXTERNAL` | n | 充電中をボードのコードから知らせる（`chg_stat` の代わり） |
| `LAYER_MODE` | 0 | 0 なし、1 そのレイヤーの間ずっと、2 切り替えたときに少しだけ、3 番号の回数だけ点滅 |
| `LAYER_SHOW_MS` | 300 | 2・3 のときの表示時間（3 は 1 回の点滅） |
| `LAYER_PERIPHERAL` | n | ペリフェラルにもレイヤーを出す |
| `LAYER_COUNT` | 8 | 色を決められるレイヤーの数 |
| `LAYER_COLORS` | `""` | レイヤー 0, 1, 2… の色（カンマ区切り。ない・0 は何も出さない） |
| `SHOW_MS` / `CONN_SHOW_MS` / `INTERVAL_MS` | 2000 / 2000 / 500 | 電池残量・接続状態を出す長さ、知らせの間 |
| `CRITICAL_BLINKS` / `CRITICAL_MS` / `CRITICAL_REPEAT_MIN` | 3 / 300 / 0 | 危険のときの点滅の回数・1 回の長さ・くり返す間隔（分、0 はくり返さない） |

---

## ⚖️ ライセンス

**MIT**

知らせの出し方は zmk-rgbled-widget（MIT, Cem Aksoylar）を元に、設定・いつもの色・PWM のために書き直しています。
