#!/usr/bin/env bash
# Rule checks that replace written rules (APP_RULES): US English, themed dialogs only, no personal paths.
# Runs in a second on Linux; CI runs it in the fast job. Usage: tools/lint.sh
set -uo pipefail
cd "$(dirname "$0")/.."
fail=0
files() { git ls-files -- "$@" ':!:third_party/**' ':!:baseline/**' ':!:**/LICENSE*' ':!:tools/lint.sh'; }
report() { if [ -n "$2" ]; then echo "FAIL: $1"; echo "$2" | head -20; fail=1; else echo "ok: $1"; fi; }

# US English in everything we write (APP_RULES "Language"). Third-party code keeps its own spelling; a line that
# must keep a British word (a fixed name such as an SVG color keyword) says lint-ok in a comment.
UK='\b(colour|colours|coloured|colouring|centre|centred|centres|behaviour|behaviours|cancelled|cancelling|analyse|analysed|analysing|grey|greys|greyed|favourite|favourites|licence|licences|initialis(e|ed|es|ing|ation)|optimis(e|ed|es|ing|ation)|organis(e|ed|es|ing|ation)|recognis(e|ed|es|ing)|customis(e|ed|es|ing|ation)|normalis(e|ed|es|ing|ation)|visualis(e|ed|es|ing|ation)|minimis(e|ed|es|ing)|maximis(e|ed|es|ing)|prioritis(e|ed|es|ing)|summaris(e|ed|es|ing)|labelled|labelling|modelled|modelling|travelled|artefact|artefacts|catalogue|whilst)\b'
report "US English spelling" "$(files '*.cpp' '*.h' '*.hpp' '*.c' '*.rc' '*.md' '*.txt' '*.sh' '*.ps1' '*.cmd' '*.yml' '*.json' '*.ini' '*.hlsl' '*.glsl' '*.py' '*.iss' | xargs -r grep -nEi "$UK" 2>/dev/null | grep -v 'lint-ok')"

# Themed dialogs only: no MessageBox or TaskDialog calls in app code (APP_RULES "Dark mode").
report "no MessageBox/TaskDialog" "$(files 'src/**' | xargs -r grep -nE '\b(MessageBox(A|W|ExA|ExW)?|TaskDialog(Indirect)?)\s*\(' 2>/dev/null | grep -vE '^[^:]+:[0-9]+:\s*(//|/?\*)')"

# Privacy: no absolute personal paths or e-mail addresses (APP_RULES "Privacy").
report "no personal paths or e-mail" "$(files | xargs -r grep -nIE '([A-Za-z]:\\\\?Users\\\\?[A-Za-z0-9._-]{2,}|/home/[a-z][a-z0-9_-]+/|/Users/[A-Za-z][A-Za-z0-9_-]+/|[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.(com|net|org|me|io))' 2>/dev/null | grep -viE 'Users\\\\?(<you>|Public|Default|runneradmin)|/home/runner/|noreply@|@users\.noreply|example\.(com|org)|git@github\.com|https?://[a-z]+@')"

# GPL-3.0 only: no "All rights reserved" in our own files (third-party code keeps its notices).
report "no all-rights-reserved notice" "$(files ':!:src/minhook/**' ':!:src/reshade/**' | xargs -r grep -nIi 'all rights reserved' 2>/dev/null)"

# Windows' own programs are started by full path (system_file), never by name alone: a name is looked up in other folders too.
report "Windows programs by full path" "$(files 'src/configurator/*' | xargs -r grep -nE 'L"(cmd|notepad|tar|ping|explorer|reg|powershell|rundll32|msiexec)\.exe"' 2>/dev/null | grep -v 'system_file(L"')"

# No ellipsis on buttons, also not on ones that show progress (APP_RULES).
report "no ellipsis on buttons" "$(files 'src/configurator/*' | xargs -r grep -nE '(mk_btn\(|SetWindowTextW\(g_[a-z_]*btn|TASKDIALOG_BUTTON|\{ [0-9]{3}, L").*(\\x2026|…|\.\.\.)"' 2>/dev/null)"

# No dead control ids in Materia (simplify-pass gardener): every ID_ in the enum is used somewhere else.
C=src/configurator
report "no unused control ids" "$(for id in $(sed -n '/^enum {$/,/^};/p' $C/ff7r_configurator.cpp | grep -o 'ID_[A-Z0-9_]*' | sort -u); do
    [ "$(cat $C/ff7r_configurator.cpp $C/*.inc | grep -cw "$id")" -le 1 ] && echo "$id"; done)"

# Materia's own menu rewrites two lines of Dear ImGui's DX11 and DX12 pixel shaders (materia_gui.cpp shader_for): an
# ImGui update that moves them must update that code too.
for IM in third_party/imgui/backends/imgui_impl_dx11.cpp third_party/imgui/backends/imgui_impl_dx12.cpp; do
    report "ImGui pixel shader anchors ($(basename $IM))" "$(for a in 'float4 main(PS_INPUT input)' 'return out_col;' 'static const char\* pixelShader'; do grep -q "$a" $IM || echo "missing in $IM: $a"; done)"
done

exit $fail
