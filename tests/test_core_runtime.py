import queue, time, unittest
from core_runtime import TaskManager

class CoreRuntimeTests(unittest.TestCase):
    def test_task_runs_and_reports_success(self):
        q=queue.Queue(); manager=TaskManager(q,max_workers=1,max_pending=1)
        try:
            handle=manager.submit(lambda ctx,x:x+1,41,task_name="test")
            self.assertEqual(handle.future.result(timeout=3),42)
            kinds=[]
            while not q.empty(): kinds.append(q.get()[0])
            self.assertIn("task_started",kinds)
            self.assertIn("task_succeeded",kinds)
        finally: manager.shutdown(wait=True)
    def test_cooperative_cancel(self):
        q=queue.Queue(); manager=TaskManager(q,max_workers=1,max_pending=1)
        def work(ctx):
            while True:
                ctx.checkpoint()
                time.sleep(0.01)
        try:
            handle=manager.submit(work)
            time.sleep(0.03); handle.cancel()
            self.assertIsNone(handle.future.result(timeout=3))
        finally: manager.shutdown(wait=True)

if __name__=="__main__": unittest.main()
