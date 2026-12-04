# 実験スクリプトの共通部分。各スクリプトの先頭で source する。
# 出力先は、リポジトリの比較出力の置き場 runs/comparisons/light_rating/（runs/ はGitの対象外）に固定する。
#   work/          本実験のrun（configs/・runs/・histories/・logs/）
#   ep_probit/     文献の手法との比較（プロビットで生成）
#   ep_logistic/   同（ロジスティックで生成）
#   results/       集計したCSV（MSE・計算時間・原因の切り分け・長い履歴）
#   figures/       plot.pyが作るグラフ
# 既存の成果物は上書きしない：`>` は既存ファイルなら失敗させ（set -C）、runや設定の作成前にも存在を確かめる。
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
OUT=$ROOT/runs/comparisons/light_rating
B=$ROOT/build/release
HERE=$ROOT/experiments/light_rating
set -C

# 引数のパスが1つでも存在すれば、上書きせずに止める。
refuse_existing() {
  local path
  for path in "$@"; do
    if [ -e "$path" ] || [ -L "$path" ]; then
      echo "既に存在するため上書きしません: $path" >&2
      exit 1
    fi
  done
}

# 作業ディレクトリの名前（work・ep_probit・ep_logistic）を確かめて、絶対パスを返す。
work_dir() {
  case $1 in
    work|ep_probit|ep_logistic) echo "$OUT/$1" ;;
    *) echo "作業ディレクトリは work・ep_probit・ep_logistic のどれかです: $1" >&2; exit 1 ;;
  esac
}
