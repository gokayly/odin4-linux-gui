#include "styles.h"

const char* get_odin_light_css() {
    return R"CSS(
window.odin-root,
.odin-root {
    background-color: #F0F0F0;
    color: #1A1A1A;
    font-family: "Segoe UI", "Noto Sans", "Adwaita Sans", sans-serif;
    font-size: 11.5px;
}

.banner-frame {
    border: 1px solid #C8D2DC;
    background-color: #FFFFFF;
}

.status-cell {
    background-color: #DCDCDC;
    border-top: 1px solid #A3A8AE;
    border-left: 1px solid #A3A8AE;
    border-right: 1px solid #FFFFFF;
    border-bottom: 1px solid #FFFFFF;
    border-radius: 0px;
    min-height: 46px;
    min-width: 0px;
    padding: 2px 2px;
}

.status-cell.active {
    background-color: #BFE0FA;
    border-top: 1px solid #4A8FD1;
    border-left: 1px solid #4A8FD1;
    border-right: 1px solid #E5F3FF;
    border-bottom: 1px solid #E5F3FF;
}

.status-cell.pass {
    background-color: #00B050;
    border-top: 1px solid #007A37;
    border-left: 1px solid #007A37;
    border-right: 1px solid #55D98D;
    border-bottom: 1px solid #55D98D;
}

.status-cell.fail {
    background-color: #D92626;
    border-top: 1px solid #991B1B;
    border-left: 1px solid #991B1B;
    border-right: 1px solid #F87171;
    border-bottom: 1px solid #F87171;
}

.status-cell-text {
    font-size: 11px;
    font-weight: 800;
    color: #333333;
}

.status-cell.active .status-cell-text {
    color: #0D3B66;
}

.status-cell.pass .status-cell-text,
.status-cell.fail .status-cell-text {
    color: #FFFFFF;
    font-size: 12.5px;
}

.status-cell-sub {
    font-size: 9.5px;
    font-family: "DejaVu Sans Mono", "Adwaita Mono", monospace;
    color: #444444;
}

.status-cell.pass .status-cell-sub,
.status-cell.fail .status-cell-sub {
    color: rgba(255, 255, 255, 0.92);
}

.id-label {
    font-size: 11px;
    font-weight: 600;
    color: #1A1A1A;
}

button.port-cell {
    background-image: none;
    background-color: #DCDCDC;
    border-top: 1px solid #A3A8AE;
    border-left: 1px solid #A3A8AE;
    border-right: 1px solid #FFFFFF;
    border-bottom: 1px solid #FFFFFF;
    border-radius: 0px;
    color: #7A7F85;
    font-size: 10px;
    font-family: "Segoe UI", "Noto Sans", sans-serif;
    font-weight: 600;
    min-width: 0px;
    min-height: 20px;
    padding: 0px 2px;
    box-shadow: none;
}

button.port-cell.connected {
    background-image: linear-gradient(180deg, #BBEAF7 0%, #98D9EC 100%);
    border-top: 1px solid #5EA8BF;
    border-left: 1px solid #5EA8BF;
    border-right: 1px solid #DDF5FC;
    border-bottom: 1px solid #DDF5FC;
    color: #0B2230;
}

button.port-cell.connected.selected {
    background-image: linear-gradient(180deg, #AEE5F6 0%, #86CFE6 100%);
    border: 1px solid #3C94B8;
    color: #061824;
}

button.port-cell.connected.no-perm {
    background-image: none;
    background-color: #FDE68A;
    border: 1px solid #D97706;
    color: #78350F;
}

separator,
separator.horizontal {
    background-image: none;
    background-color: #CFCFCF;
    border: none;
    border-bottom: 1px solid #FFFFFF;
    min-height: 1px;
    margin: 2px 0;
}

notebook.odin-tabs,
notebook.odin-tabs > header,
notebook.odin-tabs > header.top,
notebook.odin-tabs > header > tabs,
notebook.odin-tabs > header.top > tabs {
    background-color: transparent;
    background-image: none;
    border: none;
    box-shadow: none;
    outline: none;
    margin: 0;
    padding: 0;
}

notebook.odin-tabs > header.top {
    border-bottom: 1px solid #BDBDBD;
}

notebook.odin-tabs > header.top > tabs > tab {
    background-image: none;
    background-color: #ECECEC;
    border: 1px solid #C4C4C4;
    border-bottom: none;
    border-radius: 0px;
    padding: 3px 10px;
    margin-right: 1px;
    margin-bottom: 0px;
    color: #333333;
    font-size: 11px;
    font-weight: 500;
    box-shadow: none;
    outline: none;
}

notebook.odin-tabs > header.top > tabs > tab:hover {
    background-color: #F5F5F5;
    color: #111111;
}

notebook.odin-tabs > header.top > tabs > tab:checked {
    background-color: #FFFFFF;
    border-color: #BDBDBD;
    border-bottom: 1px solid #FFFFFF;
    margin-bottom: -1px;
    color: #111111;
    font-weight: 600;
}

notebook.odin-tabs > stack {
    background-color: #FFFFFF;
    border: 1px solid #BDBDBD;
    border-top: none;
    border-radius: 0px;
    box-shadow: none;
    padding: 0px;
}

.log-pad {
    background-color: #FFFFFF;
    padding: 5px;
}

scrolledwindow.log-frame {
    background-color: #FFFFFF;
    border-top: 1px solid #9E9E9E;
    border-left: 1px solid #9E9E9E;
    border-right: 1px solid #D8D8D8;
    border-bottom: 1px solid #D8D8D8;
    box-shadow: none;
}

scrolledwindow.options-scroll,
scrolledwindow.options-scroll viewport {
    background-color: #FFFFFF;
    border: none;
    box-shadow: none;
}

textview.log-view,
textview.log-view text {
    background-color: #FFFFFF;
    color: #111111;
    font-family: "DejaVu Sans Mono", "Adwaita Mono", monospace;
    font-size: 10.5px;
}

.tips-box {
    border: 1px solid #D8D8D8;
    background-color: #F5F5F5;
    padding: 6px 8px;
}

.tips-title {
    font-size: 11px;
    font-weight: 600;
    color: #1A1A1A;
}

.tips-body {
    font-size: 10.5px;
    color: #2B2B2B;
}

button.slot-btn {
    background-image: linear-gradient(180deg, #FAFAFA 0%, #EAEAEA 100%);
    background-color: #EFEFEF;
    border: 1px solid #ADADAD;
    border-radius: 2px;
    color: #1A1A1A;
    font-size: 11px;
    font-weight: 500;
    min-width: 82px;
    min-height: 25px;
    padding: 1px 6px;
    box-shadow: none;
}

button.slot-btn:hover,
button.slot-btn:focus {
    background-image: linear-gradient(180deg, #F0F7FD 0%, #DCECF9 100%);
    border-color: #0078D7;
    color: #003A6E;
}

button.slot-btn.loaded {
    border-color: #0078D7;
}

button.slot-btn:disabled {
    opacity: 0.5;
}

entry.slot-entry {
    background-image: none;
    background-color: #E7E7E7;
    border: none;
    border-bottom: 1.5px solid #A4A4A4;
    border-radius: 0px;
    color: #111111;
    padding: 3px 6px;
    min-height: 24px;
    font-size: 11px;
    box-shadow: none;
}

entry.slot-entry.has-file {
    background-color: #F6F8FA;
    border-bottom: 2px solid #0078D7;
}

entry.slot-entry:focus {
    border-bottom: 2px solid #0078D7;
}

button.mini-btn {
    background-image: linear-gradient(180deg, #FAFAFA 0%, #EAEAEA 100%);
    background-color: #EFEFEF;
    border: 1px solid #B0B0B0;
    border-radius: 2px;
    color: #222222;
    padding: 1px 7px;
    min-height: 22px;
    font-size: 10.5px;
    box-shadow: none;
}

button.mini-btn:hover {
    background-image: linear-gradient(180deg, #F0F7FD 0%, #DCECF9 100%);
    border-color: #0078D7;
    color: #003A6E;
}

button.mini-btn:disabled {
    opacity: 0.45;
}

button.act-btn {
    background-image: linear-gradient(180deg, #FAFAFA 0%, #EAEAEA 100%);
    background-color: #EFEFEF;
    border: 1px solid #ADADAD;
    border-radius: 2px;
    color: #1A1A1A;
    font-size: 11.5px;
    font-weight: 500;
    min-width: 96px;
    min-height: 28px;
    padding: 2px 12px;
    box-shadow: none;
}

button.act-btn:hover {
    background-image: linear-gradient(180deg, #F0F7FD 0%, #DCECF9 100%);
    border-color: #0078D7;
    color: #003A6E;
}

button.act-btn:disabled {
    opacity: 0.5;
}

button.act-start {
    background-image: linear-gradient(180deg, #FAFAFA 0%, #EAEAEA 100%);
    background-color: #EFEFEF;
    border: 1.5px solid #0078D7;
    border-radius: 2px;
    color: #111111;
    font-size: 11.5px;
    font-weight: 600;
    min-width: 96px;
    min-height: 28px;
    padding: 2px 12px;
    box-shadow: none;
}

button.act-start:hover {
    background-image: linear-gradient(180deg, #EBF5FC 0%, #CFE6F9 100%);
    border-color: #005FA8;
    color: #003A6E;
}

button.act-start:disabled {
    background-image: none;
    background-color: #EDEDED;
    border: 1px solid #C2C2C2;
    color: #888888;
}

checkbutton.simple-chk {
    padding: 0px;
    margin: 0px;
    min-height: 19px;
    color: #1A1A1A;
    font-size: 11px;
}

checkbutton.simple-chk check {
    background-image: none;
    background-color: #FFFFFF;
    border: 1px solid #8A8A8A;
    border-radius: 1px;
    min-width: 13px;
    min-height: 13px;
    box-shadow: none;
}

checkbutton.simple-chk check:checked {
    background-color: #0078D7;
    border-color: #005A9E;
    color: #FFFFFF;
}

checkbutton.simple-chk:disabled check {
    background-color: #E8E8E8;
    border-color: #BDBDBD;
}

entry.opt-entry {
    background-image: none;
    background-color: #FFFFFF;
    border: 1px solid #B0B0B0;
    border-radius: 1px;
    color: #111111;
    padding: 2px 5px;
    min-height: 22px;
    font-size: 10.5px;
    box-shadow: none;
}

entry.opt-entry:focus {
    border-color: #0078D7;
}

.muted-text {
    color: #555555;
    font-size: 10.5px;
}

scrolledwindow.pit-frame {
    background-color: #FFFFFF;
    border: 1px solid #B8B8B8;
    border-radius: 0px;
}

treeview.pit-tree {
    background-color: #FFFFFF;
    color: #111111;
    font-family: "DejaVu Sans Mono", "Adwaita Mono", monospace;
    font-size: 10.5px;
}

treeview.pit-tree:selected {
    background-color: #CCE4F7;
    color: #111111;
}

treeview.pit-tree header button {
    background-image: none;
    background-color: #EFEFEF;
    border: none;
    border-bottom: 1px solid #C2C2C2;
    color: #222222;
    font-size: 10.5px;
    font-weight: 600;
    padding: 3px 5px;
}
)CSS";
}
