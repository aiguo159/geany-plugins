# Design Proposal: Chat Branching Feature

**Document:** `docs/feat-chat_branching-Design_Proposal.md`  
**Status:** Approved for Implementation  
**Target:** AI-Sidekick Plugin for Geany  

---

## 1. Executive Summary

The **Chat Branching** feature enables users to fork a conversation at any point in its timeline to explore alternative ideas, prompts, or coding solutions. 

Key principles:
1. **Zero Message Duplication ($O(1)$)**: History is shared across branches rather than copied. Creating a branch inserts a single conversation row that points to its ancestor and a branch cutoff point.
2. **Turn-Pair Abstraction**: A user prompt and its associated AI response form an indivisible turn pair ($2k+1$ and $2k+2$). Branching from either message branches after that completed turn.
3. **Independent Evolution**: After a branch is created, new messages in the branch remain strictly isolated to the branch; new messages in the original chat remain strictly in the original.
4. **Standardized Auto-Naming**: Branched chats are automatically named `Original (branched)`, `Original (branched 2)`, `Original (branched 3)`, etc.
5. **Two-Stage Rollout**:
   - **Stage 1 (Current)**: Database schema migration, core branching API, recursive message retrieval, soft deletion, and top toolbar "Branch ▾" button.
   - **Stage 2**: In-message branch button/marker with branch count badges, pop-out navigation hub for bidirectional branch switching, and visual branch dividers.

---

## 2. Core Architecture: Conversation Ancestry Tree

Instead of duplicating message rows, conversations form a directed tree of branches:

```
Turn 1: [User: Prompt 1] ── [AI: Response 1]
                                 │
Turn 2: [User: Prompt 2] ── [AI: Response 2]  ◄── Branch point (M4) for Branch B & C
                                 │
                   ┌─────────────┴─────────────┐
                   ▼                           ▼
          Original continues:             Branch B:
Turn 3: [User: Prompt 3A] ── [AI: 3A]   Turn 3: [User: Prompt 3B] ── [AI: 3B]
                   │
                   ▼ (Branch point M6A)
              Branch D:
Turn 4: [User: Prompt 4D] ── [AI: 4D]
```

### Turn-Pair Principle
- User messages receive odd IDs ($1, 3, 5 \dots$).
- AI responses receive even IDs ($2, 4, 6 \dots$).
- When branching from Turn $k$ (which contains user message $2k-1$ and AI response $2k$), the branch cutoff point is set to the last message of that turn ($2k$, or $2k-1$ if the response was aborted/missing).
- A branch never splits a question from its answer.

---

## 3. Database Schema & Query Engine

### 3.1 Schema Additions (`conversations` Table)

```sql
ALTER TABLE conversations ADD COLUMN parent_conversation_id INTEGER REFERENCES conversations(id) ON DELETE SET NULL;
ALTER TABLE conversations ADD COLUMN branch_message_id INTEGER REFERENCES messages(id);
ALTER TABLE conversations ADD COLUMN is_deleted INTEGER NOT NULL DEFAULT 0;

CREATE INDEX IF NOT EXISTS idx_conversations_parent ON conversations(parent_conversation_id);
CREATE INDEX IF NOT EXISTS idx_conversations_branch_msg ON conversations(branch_message_id);
CREATE INDEX IF NOT EXISTS idx_conversations_deleted ON conversations(is_deleted);
```

- `parent_conversation_id`: Points to the conversation from which this branch diverged (`NULL` for root chats).
- `branch_message_id`: The ID of the last shared message in the parent conversation (`NULL` for root chats).
- `is_deleted`: Soft-deletion flag. Prevents cascade deletion of shared messages if a parent conversation is removed from History.

### 3.2 Recursive Ancestor Query (`db_message_list_by_conversation`)

To retrieve the complete, unified message history for a conversation:

```sql
WITH RECURSIVE ancestor_chain(conv_id, cutoff_msg_id, depth) AS (
    -- Base: target conversation itself (no cutoff for its own messages)
    SELECT id, 9223372036854775807 AS cutoff_msg_id, 0 AS depth
    FROM conversations
    WHERE id = :target_conversation_id

    UNION ALL

    -- Recursive: follow parent_conversation_id up to root
    SELECT c.parent_conversation_id, c.branch_message_id, ac.depth + 1
    FROM conversations c
    JOIN ancestor_chain ac ON c.id = ac.conv_id
    WHERE c.parent_conversation_id IS NOT NULL
)
SELECT m.id, m.conversation_id, m.role, m.content, m.ai_model_id,
       m."1st_timestamp", m."2nd_timestamp", m.status, m.attach_list
FROM ancestor_chain ac
JOIN messages m ON m.conversation_id = ac.conv_id
WHERE m.id <= ac.cutoff_msg_id
ORDER BY m.id ASC;
```

### 3.3 Deletion Safety (Soft Deletion)
When a conversation is deleted:
1. Check if other conversations have `parent_conversation_id = :id AND is_deleted = 0`.
2. If active child branches exist: mark `is_deleted = 1`. The conversation disappears from History and Search, but its messages remain intact for descendant branches.
3. If no active child branches exist: hard delete the conversation and clean up any orphaned soft-deleted ancestors.

---

## 4. Title Auto-Naming Algorithm

1. Extract the base title of the parent conversation by stripping any existing ` (branched.*)` pattern:
   `"Web Server (branched 2)"` $\rightarrow$ Base: `"Web Server"`.
2. Query existing non-deleted titles matching `Base (branched%)`.
3. Auto-assign the next suffix:
   - If no branches exist: `Base (branched)`
   - If `Base (branched)` exists: `Base (branched 2)`
   - If `Base (branched 2)` exists: `Base (branched 3)`
   - In general: `Base (branched N)` where $N = \max + 1$.

---

## 5. UI Specifications

### 5.1 Top "Branch ▾" Button (Stage 1)
- **Position**: Placed on the chat toolbar right after `jump_btn`.
- **Interaction**: Clicking always displays a `GtkMenu`:
  - `🌿 Branch from latest response`: Branches after the most recent completed turn.
  - `<Separator>`
  - `Turn 1: "<prompt snippet>"`
  - `Turn 2: "<prompt snippet>"`
  - $\dots$
- **Execution**:
  1. Determine `branch_message_id` (latest response or selected turn response).
  2. Create branch row in SQLite.
  3. Set `active_conversation_id = new_id`.
  4. Reload chat view via `chat_panel_load_active_conversation()`.
  5. Refresh History panel if open.

### 5.2 In-Message Branch Button & Hub (Stage 2)
- Added to each message header row in `ai_sidekick_viewer_gtk.c`.
- Shows a branch icon and dynamic branch count badge (`[⌥]` or `[⌥ 2]`).
- Clicking opens a pop-out sub-menu:
  - `🌿 Branch from this turn`: Creates a new branch from this turn.
  - `<Separator>`
  - `Switch branch:`
    - `• Original: "Web Server"`
    - `✓ Current:  "Web Server (branched)"`
    - `• Branch:   "Web Server (branched 2)"`

---

## 6. Implementation Stages

### Stage 1 (Implemented)
- [x] Design proposal document (`docs/feat-chat_branching-Design_Proposal.md`).
- [x] Database schema migration in `ai_sidekick_db.c`.
- [x] Auto-naming generator for `(branched N)`.
- [x] Core branching function `db_conversation_branch()`.
- [x] Recursive message retrieval CTE in `db_message_list_by_conversation()`.
- [x] Soft-deletion logic in `db_conversation_delete()`.
- [x] Top toolbar "Branch ▾" button and popup menu in `ai_sidekick_chat.c`.
- [x] Unit & integration tests in `test/`.
- [x] Changelog update in `docs/changelog.md`.

### Stage 2 (Implemented)
- [x] In-message branch button in `ai_sidekick_viewer_gtk.c`.
- [x] Dynamic branch count badges on messages.
- [x] Cross-branch switching sub-menu (parent & sibling branch navigation).
- [x] History panel tree/indentation presentation (`↳ ` prefix & `↳ branch` tag).
