/* Which model each llama pod runs — the admin panel's model picker.
 *
 *   GET /api/admin/models
 *   PUT /api/admin/models/:role?model=<file.gguf>      role = main | suggest
 *
 * The server does not start llama-server; launch.sh does. So a switch is three
 * steps, and only the first two happen here:
 *   1. the choice is written to $JO_MODELS_DIR/.choice-<role> (launch.sh reads
 *      it on every start, so the choice survives a restart of the stack);
 *   2. `$JO_MODEL_SWITCH_CMD switch-<role>` is started, detached;
 *   3. that script stops the one pod, starts it on the chosen file, waits for
 *      /health, and falls back to the previous model if the new one does not
 *      load. Its verdict is read from $JO_MODEL_STATE_DIR/model-switch.status.
 *
 * While a pod is reloading (minutes for a 16 GB file) every call to it fails
 * as llm_unreachable; a search in flight degrades. The panel says so before
 * the operator confirms.
 *
 * The embedding model is listed and not switchable: the stored vectors were
 * made by it, and another model's vectors are not comparable with them.
 *
 * Without JO_MODELS_DIR / JO_MODEL_SWITCH_CMD (a server not started by
 * launch.sh) the list still answers, with "switchable": false and the reason.
 */
#ifndef JO_MODELSAPI_H
#define JO_MODELSAPI_H

/* malloc'd JSON, or NULL on allocation failure. */
char *modelsapi_list(void);

/* Choose `model` (a file name inside JO_MODELS_DIR) for `role`. Returns the
 * same JSON as modelsapi_list() with *status 202 (switch started) or 200
 * (already the running model), or an {"error":...} body with 400/404/409/503.
 * *started is set to 1 only when a switch was actually started. */
char *modelsapi_switch(const char *role, const char *model, int *status,
                       int *started);

#endif
