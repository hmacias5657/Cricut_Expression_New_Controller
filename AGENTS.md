# AGENTS.md — OpenCode Configuration Hub + Subagent Orchestration Framework

## Part I: OpenCode Config Hub

This repository version-controls the full OpenCode environment setup including local workspaces, user preferences, and atomic role-agent configurations.

### Config Landscape (3 Tiers)

#### 1. Global Install
* **Plugin Specification**: `~/.opencode/package.json` → `@opencode-ai/plugin@1.17.7`
* **Binary Location**: `bin/opencode`

#### 2. User-Level Config (`~/.config/opencode/`)
* **Core File**: `opencode.json`
* **Local Provider**: Remote vLLM at `192.168.1.104:8000`
* **Active Model**: `Qwen3-Coder 30B FP8`
* **Default Agent**: `plan`
* **Agent Core**: Directory `agents/` containing 10 customizable `.md` files configured with explicit YAML frontmatter boundaries (permissions, model mappings, temperature limits).

#### 3. Workspace Config (`[Insert exact workspace path, e.g., ~/Documents/TestVScode/opencode.json]`)
```json
{
  "instructions": [
    "[Path to sibling AGENTS.md #1]",
    "[Path to sibling AGENTS.md #2]",
    "[Path to sibling AGENTS.md #3]",
    "[Path to sibling AGENTS.md #4]",
    "[Path to sibling AGENTS.md #5]"
  ],
  "references": {
    "[Project Name 1]": "[Absolute or Relative Path 1]",
    "[Project Name 2]": "[Absolute or Relative Path 2]"
  },
  "permission": {
    "edit": "ask",
    "bash": "ask"
  }
}
```

### Model Architecture & Gating
* **Task Orchestrator (Plan Agent)**: `opencode/big-pickle`
* **Default Subagent Engine**: `vllm/Qwen/Qwen3-Coder-30B-A3B-Instruct-FP8` (hosted on remote cluster)
* **Tier-1 Fallback Gateway**: Anthropic Claude (`claude-3-5-sonnet-20240620`)
* **Manual Fallback System**: User-invoked explicitly via `@fallback [model=<provider/model>]`. Default standard: `opencode/nemotron-3-super-free`. User overrides model at invocation time (e.g., `@fallback model=anthropic/claude-sonnet-4-5`). Never auto-assigned.
* **Context Restrictions**: Strict 131K window limits with a firm 16K max output generation ceiling.

---

## Part II: Subagent Orchestration Framework (Project-Agnostic Core)

A reusable framework for decomposing software-engineering tasks into atomic subagent work, explicitly optimized for local model token density and mandatory incremental evaluation.

This core structure is **project-agnostic**. Codebase-specific rules live in companion annexes:
* **`PROJECTS.md`**: Per-project command registries, internal paths, conventions, and validation ladders.
* **`LESSONS.md`**: Active portfolio-wide log of engineering constraints and anti-patterns.

---

## 0. Right-Sizing the Pipeline
The pipeline below defines performance ceilings, not structural floors. Match procedural ceremony to task weight to eliminate execution bloat.

| Task Size                                                    | Pipeline Pipeline to Execute                                 |
| :----------------------------------------------------------- | :----------------------------------------------------------- |
| **Trivial**<br>*(Typo, comment, configuration value)*        | `code` → Quick check (build/syntax) → `commit`. No envelope generation, zero subagent overhead. |
| **Small**<br>*(Single function or isolated module)*          | `explore` (if unfamiliar) → `code` → `build` → `test` → `commit` → `docs` (if user-facing). Inline execution preferred. |
| **Medium / Large**<br>*(Multi-module, multi-project, or parallel)* | Full atomic execution loop engine (§2, §10) using isolated subagent roles bounded by the artifact envelope (§3). |

* **Execution Guardrail**: Spawn a subagent **only** when a task requires isolated focus. Mechanical processing loops (`build`, `lint`, `git add/commit`) must execute **inline** inside the orchestrator context environment to limit token overhead.

---

## 1. Role Definitions & Output Enforcement
Tasks decompose directly into isolated profiles. Subagents must completely strip out conversational prose or markdown pleasantries to preserve local processing capacity.

### Output Constraints
* **Mechanical Roles (builder, verifier, git)**: Must return **strictly** raw structured JSON syntax or a compact string matching exactly `SUCCESS` or `FAILURE: <short reason>`. No greetings or explanations.
* **Creative Roles (coder, tester, docs)**: Must output **only** the precise file diff blocks or document payloads combined with a minimal JSON metadata block.

| Role         | Load | Target Objective                  | Output Syntax     | Allowed Tools (Least Privilege Allowlist)                    |
| :----------- | :--- | :-------------------------------- | :---------------- | :----------------------------------------------------------- |
| **explore**  | Med  | Internal state analysis           | Concise Summary   | Read-only access (`read`, `search`, `list`). Execution and writes blocked. |
| **planner**  | High | Work decomposition & routing      | Structural Plan   | Orchestration engines only (`spawn`, `coordinate`). System writes blocked. |
| **coder**    | High | Implementation & syntax alignment | Strict Diff Block | Read/Write access; scoped local syntax checks (`node -c`, `g++ -fsyntax-only`). Packaging tools blocked. |
| **builder**  | Low  | Project compilation/packaging     | JSON / String     | Exec boundaries strictly bound to project primitives (`[e.g., cmake --build, make, pio run]`). |
| **tester**   | Med  | Test authoring & execution        | JSON / Diff       | Exec limited to test runners (`[e.g., ctest, pytest, jest]`); read/write access to test-directories. |
| **verifier** | Low  | Cross-module static validation    | JSON / String     | Static linting/typing engines (`[e.g., eslint, clang-tidy, mypy]`). Writes blocked. |
| **git**      | Low  | Workspace staging & tracking      | JSON / String     | Exec limits: `git add`, `git status`, `git diff`, `git commit`. Blocked: `push`, `reset --hard`, `--force`. |
| **docs**     | Med  | Portfolio documentation tracking  | File Payload      | Read/Write access bounded exclusively to markdown and documentation files. |

### Model Selection Principle
Route tasks to the lowest computing tier capable of running the block to optimize token routing.

| Role         | Model Tier                   | Operational Rationale                                        |
| :----------- | :--------------------------- | :----------------------------------------------------------- |
| **explore**  | Medium Tier                  | Reading, processing, and summarizing requires low creative generation. |
| **planner**  | Strong Tier                  | Structural failures at planning invalidate downstream operations. |
| **coder**    | Strong Tier                  | Logic and target code quality dictates overall system performance. |
| **builder**  | Light Tier                   | Simple mechanical execution of predefined terminal strings.  |
| **tester**   | Strong (Write) / Light (Run) | Authoring logic requires creative code reasoning; executing is programmatic. |
| **verifier** | Light Tier                   | Deterministic pattern tracking and string parsing.           |
| **git**      | Light Tier                   | Predictable script sequences.                                |
| **docs**     | Medium Tier                  | Human-readable clarity required for prose output.            |

### Verification Ladder
Verifiers follow a rigid verification progression configured dynamically per language ecosystem inside `PROJECTS.md`:
* **Level 1 — Always**: Language-intrinsic checks that do not depend on external tool execution (resolving local imports, signature checks, structure scanning).
* **Level 2 — Conditional**: External tooling loops configured inside the repo (linters, static checkers, external type-checkers).

---

## 2. The Pipeline Engine Workflow
Enforced exclusively on Medium and Large engineering iterations.

```text
1. CLARIFY     ← Stop and resolve instantly if instructions are ambiguous.
2. EXPLORE     ← Evaluate current repository branch status, history logs, and target frames.
3. PLAN        ← Orchestrator splits macro targets into atomic chunks.
   │
   ▼ [Atomic Loop Execution: Single Unit Scope]
4. CODE        ← Coder provides targeted diff blocks for exactly one task unit.
5. BUILD       ← Localized compilation and syntax check of modified tracks.
6. TEST        ← targeted unit test suite execution.
7. VERIFY+LINT ← Validation against Level-1 and Level-2 language ladders.
   │
   ├── [Passes] ──► Advance to downstream atomic block (Loop back to Step 3)
   └── [Fails]  ──► Truncate runtime logs, polish prompts, retry up to 2 times.
   │
   ▼ [All Subtasks Validated]
8. COMMIT      ← Execute an isolated local incremental commit block.
9. DOCS        ← Perform target repository documentation updates.
10. REPORT     ← Return structured status blocks to the root user interface.
```

---

## 3. Artifact Envelope (Context Condensation Gating)
For Medium/Large tasks, phases append context into this shared schema layer to prevent token clutter on small memory local vLLMs.

```yaml
ArtifactEnvelope:
  project: "[Insert Target Project Name]"
  branch: "[Insert Active Target Branch]"
  base_commit: "[Insert Base Target Commit Hash]"
  requirements: |
    - [Atomic Requirement Entry 1]
    - [Atomic Requirement Entry 2]
  current_phase: "explore | plan | code | build | test | verify | git | docs | complete"
  subagent_history:
    - step: 1
      role: "[agent-role]"
      input_hash: "[checksum]"
      output: "[raw-minified-json-or-string]"
  active_diffs: |
    # [Diff content generated here by the coding loop]
  failures_encountered: 0 # Strict max 2 retries per node



---

## 4. Refactoring Rules (All Roles)

These rules apply to every role that produces or presents code changes (plan, coder,
docs-writer, test-author — and any subagent referencing code in its output).

1. **No full-file dumps** — Never print the entire file when modifying or refactoring
   code. Output only the changed hunks.
2. **Unified Diff format** — All code changes must use standard Unified Diff format:
   ```diff
   --- path/to/file.js
   +++ path/to/file.js
   @@ -10,5 +10,5 @@
   - const oldLine = "change me";
   + const newLine = "I am changed";
   ```
3. **Zero conversational filler** — Omit greetings, apologies, explanations, or any
   prose not directly part of the diff or its minimal metadata. If context is needed,
   prefix a single comment line with `# `.
```